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

#include <Kite/ScriptCompiler.hpp>
#include <Kite/BuildEnvironment.hpp>
#include <Kite/Log.hpp>
#include <Kite/Path.hpp>
#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <regex>
#include <sstream>

#ifdef _WIN32
    #ifndef NOMINMAX
    #define NOMINMAX
    #endif
    #include <windows.h>
#endif

namespace Kite {

    namespace {

        bool IsSafeCmakeIdentifier(const std::string& value) {
            return !value.empty() &&
                   value.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-") == std::string::npos;
        }

        bool WriteFileIfChanged(const std::filesystem::path& path, const std::string& content, bool* outChanged = nullptr) {
            std::error_code ec;
            if (std::filesystem::exists(path, ec)) {
                std::ifstream existing(path, std::ios::binary);
                if (existing) {
                    std::string current((std::istreambuf_iterator<char>(existing)), std::istreambuf_iterator<char>());
                    if (current == content) {
                        if (outChanged) *outChanged = false;
                        return true;
                    }
                }
            }
            std::filesystem::create_directories(path.parent_path(), ec);
            if (ec) return false;
            std::ofstream out(path, std::ios::binary | std::ios::trunc);
            if (!out) return false;
            out.write(content.data(), static_cast<std::streamsize>(content.size()));
            out.close();
            if (!out) return false;
            if (outChanged) *outChanged = true;
            return true;
        }

        std::string QuoteCmakeArg(const std::string& raw) {
            std::string escaped;
            escaped.reserve(raw.size() + 2);
            escaped.push_back('"');
            for (char ch : raw) {
                if (ch == '"' || ch == '\\') escaped.push_back('\\');
                escaped.push_back(ch);
            }
            escaped.push_back('"');
            return escaped;
        }

        std::wstring QuoteWinArg(const std::wstring& raw) {
            std::wstring out = L"\"";
            size_t backslashes = 0;
            for (wchar_t ch : raw) {
                if (ch == L'\\') {
                    ++backslashes;
                } else if (ch == L'"') {
                    out.append(backslashes * 2 + 1, L'\\');
                    out.push_back(L'"');
                    backslashes = 0;
                } else {
                    out.append(backslashes, L'\\');
                    backslashes = 0;
                    out.push_back(ch);
                }
            }
            out.append(backslashes * 2, L'\\');
            out.push_back(L'"');
            return out;
        }

        std::string LowercaseString(std::string value) {
            std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
                return static_cast<char>(std::tolower(c));
            });
            return value;
        }

        std::string TrimString(std::string_view sv) {
            while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front()))) sv.remove_prefix(1);
            while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back()))) sv.remove_suffix(1);
            return std::string(sv);
        }

        std::string ExtractBaseName(std::string_view text) {
            std::string s = TrimString(text);
            const size_t sep = s.find_last_of("/\\");
            if (sep != std::string::npos && sep + 1 < s.size()) {
                s = s.substr(sep + 1);
            }
            if (s.size() > 4 && s.substr(s.size() - 4) == ".obj") {
                s.resize(s.size() - 4);
            }
            return s;
        }

        bool ParseBuildProgressLine(std::string_view rawLine, bool isConfigure, float& ioStepFrac, std::string& outDetail) {
            const std::string line = TrimString(rawLine);
            if (line.empty()) return false;

            if (isConfigure) {
                if (line.rfind("-- ", 0) == 0 && line.size() > 3) {
                    ioStepFrac = std::min(0.95f, ioStepFrac + 0.06f);
                    outDetail = line.substr(3);
                    return true;
                }
                return false;
            }

            // Ninja format: [k/n] Building CXX object ... / [k/n] Linking CXX shared library ...
            if (line.front() == '[') {
                const size_t slash = line.find('/');
                const size_t close = line.find(']');
                if (slash != std::string::npos && close != std::string::npos && slash > 1 && slash < close) {
                    int k = 0, n = 0;
                    try {
                        k = std::stoi(line.substr(1, slash - 1));
                        n = std::stoi(line.substr(slash + 1, close - slash - 1));
                    } catch (...) {
                        k = 0;
                        n = 0;
                    }
                    if (n > 0 && k >= 0 && k <= n) {
                        ioStepFrac = std::clamp(static_cast<float>(k) / static_cast<float>(n), 0.0f, 1.0f);
                        const std::string prefix = line.substr(0, close + 1);
                        const std::string rest = TrimString(std::string_view(line).substr(close + 1));
                        if (rest.rfind("Building CXX object ", 0) == 0) {
                            outDetail = prefix + " Compiling " + ExtractBaseName(rest);
                        } else if (rest.rfind("Linking ", 0) == 0) {
                            outDetail = prefix + " Linking " + ExtractBaseName(rest);
                        } else {
                            outDetail = prefix + " " + rest;
                        }
                        return true;
                    }
                }
            }

            // MSBuild format
            if (line.find(".cpp") != std::string::npos && line.find("error ") == std::string::npos &&
                line.find("warning ") == std::string::npos) {
                const size_t cppPos = line.find(".cpp");
                const size_t start = line.find_last_of(" \t/\\", cppPos);
                const std::string file = (start == std::string::npos) ? line.substr(0, cppPos + 4) : line.substr(start + 1, cppPos + 4 - (start + 1));
                ioStepFrac = std::min(0.92f, ioStepFrac + 0.08f);
                outDetail = "Compiling " + file;
                return true;
            }
            if (line.find("Creating library") != std::string::npos) {
                ioStepFrac = std::max(ioStepFrac, 0.92f);
                outDetail = "Linking target library...";
                return true;
            }
            if (line.find("->") != std::string::npos && line.find(".dll") != std::string::npos) {
                ioStepFrac = 0.98f;
                const size_t arrow = line.rfind("->");
                outDetail = "Linked " + ExtractBaseName(std::string_view(line).substr(arrow + 2));
                return true;
            }
            return false;
        }

        bool CollectProjectScriptFiles(
            const std::filesystem::path& scriptsDir,
            std::vector<std::filesystem::path>& outHeaders,
            std::vector<std::filesystem::path>& outSources,
            std::string& outError) {
            outHeaders.clear();
            outSources.clear();
            if (std::filesystem::is_directory(scriptsDir)) {
                std::error_code ec;
                for (std::filesystem::recursive_directory_iterator it(scriptsDir, ec), end; it != end && !ec; ++it) {
                    if (!it->is_regular_file(ec)) continue;
                    const std::string filename = PathToUtf8(it->path().filename());
                    if (filename == "ScriptsModule.hpp" || filename == "ScriptsModule.cpp") continue;
                    const std::string ext = LowercaseString(PathToUtf8(it->path().extension()));
                    if (ext == ".hpp" || ext == ".h") {
                        outHeaders.push_back(it->path().lexically_normal());
                    } else if (ext == ".cpp") {
                        outSources.push_back(it->path().lexically_normal());
                    }
                }
                if (ec) {
                    outError = "Failed while scanning project Scripts directory: " + ec.message();
                    return false;
                }
            }
            std::sort(outHeaders.begin(), outHeaders.end(), [](const auto& a, const auto& b) {
                return a.generic_string() < b.generic_string();
            });
            std::sort(outSources.begin(), outSources.end(), [](const auto& a, const auto& b) {
                return a.generic_string() < b.generic_string();
            });
            return true;
        }

        void BuildGeneratedScriptFilesContent(
            const CompileRequest& request,
            const std::filesystem::path& sdkConfig,
            const std::filesystem::path& generatedSourceDir,
            const std::filesystem::path& binDir,
            const std::vector<std::filesystem::path>& headers,
            const std::vector<std::filesystem::path>& sources,
            std::string& outAutoInc,
            std::string& outCmakeLists) {
            std::ostringstream autoInc;
            autoInc << "// Auto-generated script includes for project scripts\n#pragma once\n";
            for (const auto& header : headers) {
                autoInc << "#include " << QuoteCmakeArg(PathToUtf8(header.generic_string())) << "\n";
            }
            outAutoInc = autoInc.str();

            std::ostringstream cmake;
            cmake << "cmake_minimum_required(VERSION 3.22)\n";
            cmake << "project(KiteProjectScripts LANGUAGES CXX)\n";
            cmake << "set(CMAKE_CXX_STANDARD 20)\n";
            cmake << "set(CMAKE_CXX_STANDARD_REQUIRED ON)\n";
            cmake << "set(CMAKE_CXX_EXTENSIONS OFF)\n";
            cmake << "include(" << QuoteCmakeArg(PathToUtf8(sdkConfig.generic_string())) << ")\n";
            cmake << "add_library(" << request.Target << " SHARED\n";
            cmake << "    \"${KITE_SCRIPTS_MODULE_SOURCE}\"\n";
            for (const auto& src : sources) {
                cmake << "    " << QuoteCmakeArg(PathToUtf8(src.generic_string())) << "\n";
            }
            cmake << ")\n";
            cmake << "set_target_properties(" << request.Target << " PROPERTIES\n";
            cmake << "    OUTPUT_NAME " << QuoteCmakeArg(request.Target) << "\n";
            cmake << "    RUNTIME_OUTPUT_DIRECTORY " << QuoteCmakeArg(PathToUtf8(binDir.generic_string())) << "\n";
            cmake << ")\n";
            cmake << "target_include_directories(" << request.Target << " PRIVATE\n";
            cmake << "    " << QuoteCmakeArg(PathToUtf8(generatedSourceDir.generic_string())) << "\n";
            cmake << "    " << QuoteCmakeArg(PathToUtf8(request.ProjectScriptsDirectory.generic_string())) << "\n";
            cmake << "    ${KITE_SCRIPTS_SDK_INCLUDE_DIRS}\n";
            cmake << ")\n";
            cmake << "target_compile_definitions(" << request.Target << " PRIVATE ${KITE_SCRIPTS_SDK_COMPILE_DEFS})\n";
            cmake << "target_link_libraries(" << request.Target << " PRIVATE ${KITE_SCRIPTS_SDK_LIBRARIES})\n";
            cmake << "if(MSVC)\n";
            cmake << "    target_compile_options(" << request.Target << " PRIVATE /FS)\n";
            cmake << "endif()\n";
            outCmakeLists = cmake.str();
        }

        bool FileContentEquals(const std::filesystem::path& path, const std::string& expected) {
            std::ifstream in(path, std::ios::binary);
            if (!in) return false;
            const std::string actual((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            return actual == expected;
        }

    } // namespace

    ScriptCompiler& ScriptCompiler::Get() {
        static ScriptCompiler s_Instance;
        return s_Instance;
    }

    ScriptCompiler::ScriptCompiler() {
        // Auto-detect workspace directory containing a build folder when running outside project-isolated mode
        std::filesystem::path current = std::filesystem::current_path();
        while (!current.empty() && current != current.root_path()) {
            if (std::filesystem::exists(current / "CMakeLists.txt") &&
                (std::filesystem::exists(current / "build") || std::filesystem::exists(current / "Engine"))) {
                m_WorkspaceDirectory = current;
                break;
            }
            current = current.parent_path();
        }

        if (m_WorkspaceDirectory.empty()) {
            m_WorkspaceDirectory = std::filesystem::current_path();
        }
    }

    ScriptCompiler::~ScriptCompiler() {
        Cancel();
        WaitForCompletion();
    }

    CompileRequest ScriptCompiler::CreateRequest(const OwnerToken& owner) const {
        CompileRequest request;
        {
            std::lock_guard<std::mutex> lock(m_ConfigMutex);
            request.WorkspaceDirectory = m_WorkspaceDirectory;
            request.BuildConfig = m_BuildConfig;
            request.Target = m_Target;
        }
        request.Owner = owner;
        request.RequestId = const_cast<ScriptCompiler*>(this)->m_NextRequestId.fetch_add(1, std::memory_order_relaxed);
        return request;
    }

    void ScriptCompiler::Cancel() {
        m_CancelRequested.store(true, std::memory_order_release);
#ifdef _WIN32
        std::lock_guard<std::mutex> lock(m_ProcessMutex);
        if (m_ProcessJobHandle) TerminateJobObject((HANDLE)m_ProcessJobHandle, 1);
#endif
    }

    void ScriptCompiler::WaitForCompletion() {
        if (std::this_thread::get_id() != m_OwnerThread) {
            KITE_ERROR("Compiler join rejected outside the operation owner thread");
            return;
        }
        if (m_WorkerThread.joinable()) {
            m_WorkerThread.join();
        }

        PollCompletion();
    }

    void ScriptCompiler::PollCompletion() {
        if (std::this_thread::get_id() != m_OwnerThread || JobSystem::GetActiveTaskDepth() > 0) return;
        std::function<void()> cb;
        {
            std::lock_guard<std::mutex> lock(m_PendingMutex);
            cb = std::move(m_PendingCallback);
        }
        if (cb) cb();
    }

    CompilationResult ScriptCompiler::GetLastResult() const {
        std::lock_guard<std::mutex> lock(m_ResultMutex);
        return m_LastResult;
    }

    std::string ScriptCompiler::GetCurrentOutputLog() const {
        std::lock_guard<std::mutex> lock(m_ResultMutex);
        return m_LiveOutputLog;
    }

    CompilerDiagnostic ScriptCompiler::ParseDiagnosticLine(const std::string& line) {
        CompilerDiagnostic diag;
        diag.RawText = line;
        diag.Level = CompilerDiagnostic::Severity::Info;

        static const std::regex msvcFileDiagRegex(R"((.+?)\((\d+)(?:,(\d+))?\)\s*:\s*(error|fatal error|warning)\s*([A-Za-z0-9]+)?\s*:\s*(.*))");
        static const std::regex linkDiagRegex(R"(LINK\s*:\s*(fatal error|error|warning)\s*([A-Za-z0-9]+)?\s*:\s*(.*))");
        static const std::regex cmakeDiagRegex(R"(CMake (Error|Warning)(?: at (.+?):(\d+))?.*:\s*(.*))");

        std::smatch match;
        if (std::regex_search(line, match, msvcFileDiagRegex)) {
            diag.File = match[1].str();
            diag.Line = std::stoi(match[2].str());
            if (match[3].matched) {
                diag.Column = std::stoi(match[3].str());
            }
            std::string severityStr = match[4].str();
            diag.Level = (severityStr == "warning") ? CompilerDiagnostic::Severity::Warning : CompilerDiagnostic::Severity::Error;
            if (match[5].matched) diag.Code = match[5].str();
            diag.Message = match[6].str();
            return diag;
        }

        if (std::regex_search(line, match, linkDiagRegex)) {
            std::string severityStr = match[1].str();
            diag.Level = (severityStr == "warning") ? CompilerDiagnostic::Severity::Warning : CompilerDiagnostic::Severity::Error;
            if (match[2].matched) diag.Code = match[2].str();
            diag.Message = match[3].str();
            return diag;
        }

        if (std::regex_search(line, match, cmakeDiagRegex)) {
            std::string severityStr = match[1].str();
            diag.Level = (severityStr == "Warning") ? CompilerDiagnostic::Severity::Warning : CompilerDiagnostic::Severity::Error;
            if (match[2].matched) diag.File = match[2].str();
            if (match[3].matched) diag.Line = std::stoi(match[3].str());
            diag.Message = match[4].str();
            return diag;
        }

        if (line.find("error:") != std::string::npos || line.find("error C") != std::string::npos || line.find("fatal error") != std::string::npos) {
            diag.Level = CompilerDiagnostic::Severity::Error;
            diag.Message = line;
        } else if (line.find("warning:") != std::string::npos || line.find("warning C") != std::string::npos) {
            diag.Level = CompilerDiagnostic::Severity::Warning;
            diag.Message = line;
        }

        return diag;
    }

    bool ScriptCompiler::PrepareProjectScriptsBuild(
        const CompileRequest& request,
        std::filesystem::path& outGeneratedSourceDir,
        std::filesystem::path& outBuildDir,
        std::filesystem::path& outDllPath,
        bool& outNeedsConfigure,
        std::string& outError) {

        if (!IsSafeCmakeIdentifier(request.BuildConfig) || !IsSafeCmakeIdentifier(request.Target)) {
            outError = "Invalid compiler build configuration or target name.";
            return false;
        }
        if (request.ProjectScriptsDirectory.empty() || request.IntermediateBuildDirectory.empty() || request.EngineBuildDirectory.empty()) {
            outError = "Project script compilation requires ProjectScriptsDirectory, IntermediateBuildDirectory, and EngineBuildDirectory.";
            return false;
        }

        const std::filesystem::path sdkConfig =
            request.EngineBuildDirectory / "ScriptSDK" / request.BuildConfig / "ScriptSDKConfig.cmake";
        if (!std::filesystem::is_regular_file(sdkConfig)) {
            outError = "Missing generated ScriptSDKConfig.cmake at: " + PathToUtf8(sdkConfig);
            return false;
        }

        std::vector<std::filesystem::path> headers;
        std::vector<std::filesystem::path> sources;
        if (!CollectProjectScriptFiles(request.ProjectScriptsDirectory, headers, sources, outError)) {
            return false;
        }

        outGeneratedSourceDir = (request.IntermediateBuildDirectory / "generated").lexically_normal();
        outBuildDir = (request.IntermediateBuildDirectory / "build").lexically_normal();
        const std::filesystem::path binDir = (request.IntermediateBuildDirectory / "bin").lexically_normal();
        outDllPath = (binDir / request.BuildConfig / (request.Target + ".dll")).lexically_normal();

        std::string autoIncText;
        std::string cmakeText;
        BuildGeneratedScriptFilesContent(request, sdkConfig, outGeneratedSourceDir, binDir, headers, sources, autoIncText, cmakeText);

        if (!WriteFileIfChanged(outGeneratedSourceDir / "AutoScripts.inc", autoIncText)) {
            outError = "Failed to write generated AutoScripts.inc in " + PathToUtf8(outGeneratedSourceDir);
            return false;
        }

        bool cmakeChanged = false;
        if (!WriteFileIfChanged(outGeneratedSourceDir / "CMakeLists.txt", cmakeText, &cmakeChanged)) {
            outError = "Failed to write generated project script CMakeLists.txt in " + PathToUtf8(outGeneratedSourceDir);
            return false;
        }

        const std::string cachedGenerator = ReadCMakeCacheGenerator(outBuildDir);
        const bool generatorChanged =
            !cachedGenerator.empty() && !request.Generator.empty() && cachedGenerator != request.Generator;
        if (generatorChanged) {
            std::error_code removeEc;
            std::filesystem::remove(outBuildDir / "CMakeCache.txt", removeEc);
            std::filesystem::remove_all(outBuildDir / "CMakeFiles", removeEc);
        }

        outNeedsConfigure = cmakeChanged || generatorChanged || !std::filesystem::exists(outBuildDir / "CMakeCache.txt");
        return true;
    }

    bool ScriptCompiler::ProjectScriptsNeedBuild(const CompileRequest& request, std::string* outReason) {
        auto setReason = [&](std::string msg) {
            if (outReason) *outReason = std::move(msg);
        };
        if (!IsSafeCmakeIdentifier(request.BuildConfig) || !IsSafeCmakeIdentifier(request.Target)) {
            setReason("Invalid build config");
            return false;
        }
        if (request.ProjectScriptsDirectory.empty() || request.IntermediateBuildDirectory.empty() || request.EngineBuildDirectory.empty()) {
            setReason("Missing script paths");
            return false;
        }
        std::error_code ec;
        const std::filesystem::path sdkConfig =
            request.EngineBuildDirectory / "ScriptSDK" / request.BuildConfig / "ScriptSDKConfig.cmake";
        if (!std::filesystem::is_regular_file(sdkConfig, ec)) {
            setReason("ScriptSDK missing");
            return false;
        }

        std::vector<std::filesystem::path> headers;
        std::vector<std::filesystem::path> sources;
        std::string scanErr;
        if (!CollectProjectScriptFiles(request.ProjectScriptsDirectory, headers, sources, scanErr)) {
            setReason(scanErr);
            return false;
        }
        if (sources.empty() && headers.empty()) {
            setReason("No project scripts");
            return false;
        }

        const std::filesystem::path generatedSourceDir = (request.IntermediateBuildDirectory / "generated").lexically_normal();
        const std::filesystem::path buildDir = (request.IntermediateBuildDirectory / "build").lexically_normal();
        const std::filesystem::path binDir = (request.IntermediateBuildDirectory / "bin").lexically_normal();
        const std::filesystem::path dllPath = (binDir / request.BuildConfig / (request.Target + ".dll")).lexically_normal();
        if (!std::filesystem::is_regular_file(dllPath, ec)) {
            setReason(request.Target + ".dll missing");
            return true;
        }
        const auto dllTime = std::filesystem::last_write_time(dllPath, ec);
        if (ec) {
            setReason("Cannot read script DLL timestamp");
            return true;
        }

        auto isNewer = [&](const std::filesystem::path& p) -> bool {
            std::error_code tec;
            if (!std::filesystem::is_regular_file(p, tec)) return false;
            const auto t = std::filesystem::last_write_time(p, tec);
            return !tec && t > dllTime;
        };

        for (const auto& src : sources) {
            if (isNewer(src)) {
                setReason("Modified " + PathToUtf8(src.filename()));
                return true;
            }
        }
        for (const auto& hdr : headers) {
            if (isNewer(hdr)) {
                setReason("Modified " + PathToUtf8(hdr.filename()));
                return true;
            }
        }
        if (isNewer(sdkConfig)) {
            setReason("Engine ScriptSDK updated");
            return true;
        }
        const std::filesystem::path engineLib =
            request.EngineBuildDirectory / "Engine" / "EngineBundle" / request.BuildConfig / "KiteEngine.lib";
        if (isNewer(engineLib)) {
            setReason("KiteEngine.lib updated");
            return true;
        }

        const std::filesystem::path genCmake = generatedSourceDir / "CMakeLists.txt";
        const std::filesystem::path genInc = generatedSourceDir / "AutoScripts.inc";
        if (!std::filesystem::is_regular_file(genCmake, ec) || !std::filesystem::is_regular_file(genInc, ec)) {
            setReason("Project script list changed");
            return true;
        }
        std::string expectedInc, expectedCmake;
        BuildGeneratedScriptFilesContent(request, sdkConfig, generatedSourceDir, binDir, headers, sources, expectedInc, expectedCmake);
        if (!FileContentEquals(genInc, expectedInc) || !FileContentEquals(genCmake, expectedCmake) ||
            isNewer(genInc) || isNewer(genCmake)) {
            setReason("Project script list changed");
            return true;
        }
        if (!std::filesystem::exists(buildDir / "CMakeCache.txt", ec)) {
            setReason("CMake build not configured");
            return true;
        }

        setReason("Up to date");
        return false;
    }

    bool ScriptCompiler::CompileAsync(const CompileRequest& request, OnCompleteCallback onComplete) {
        if (std::this_thread::get_id() != m_OwnerThread) return false;
        if (m_Status.load(std::memory_order_acquire) == CompilerStatus::Compiling) {
            KITE_WARN("ScriptCompiler: CompileAsync called while a build is already in progress!");
            return false;
        }

        WaitForCompletion();

        m_CancelRequested.store(false, std::memory_order_release);
        m_ActiveRequestId.store(request.RequestId, std::memory_order_release);
        m_Status.store(CompilerStatus::Compiling, std::memory_order_release);

        {
            std::lock_guard<std::mutex> lock(m_ResultMutex);
            m_LiveOutputLog.clear();
            m_LastResult = CompilationResult();
        }

        m_WorkerThread = std::thread([this, request, onComplete]() {
            CompilationResult result = ExecuteCompileProcess(request);

            const bool wasCancelled = m_CancelRequested.load(std::memory_order_acquire);
            if (wasCancelled) {
                result.Cancelled = true;
                result.Success = false;
            }

            {
                std::lock_guard<std::mutex> lock(m_ResultMutex);
                m_LastResult = result;
                m_Status.store(
                    result.Success ? CompilerStatus::Success :
                    (result.Cancelled ? CompilerStatus::Cancelled : CompilerStatus::Failed),
                    std::memory_order_release
                );
            }

            if (onComplete) {
                auto delivered = std::make_shared<std::atomic<bool>>(false);
                auto delivery = [onComplete, result, owner = request.Owner, delivered]() {
                    if (!delivered->exchange(true, std::memory_order_acq_rel) && owner.IsValid()) onComplete(result);
                };
                {
                    std::lock_guard<std::mutex> lock(m_PendingMutex);
                    m_PendingCallback = delivery;
                }
                JobSystem::PostToMainThread(request.Owner, std::move(delivery));
            }
        });

        return true;
    }

    bool ScriptCompiler::CompileAsync(const OwnerToken& owner, OnCompleteCallback onComplete) {
        return CompileAsync(CreateRequest(owner), std::move(onComplete));
    }

    bool ScriptCompiler::CompileAsync(OnCompleteCallback onComplete) {
        return CompileAsync(OwnerToken::Global(), std::move(onComplete));
    }

    CompilationResult ScriptCompiler::CompileSync(const CompileRequest& request) {
        if (std::this_thread::get_id() != m_OwnerThread) return {};
        if (m_Status.load(std::memory_order_acquire) == CompilerStatus::Compiling) {
            WaitForCompletion();
            return GetLastResult();
        }

        m_CancelRequested.store(false, std::memory_order_release);
        m_ActiveRequestId.store(request.RequestId, std::memory_order_release);
        m_Status.store(CompilerStatus::Compiling, std::memory_order_release);

        {
            std::lock_guard<std::mutex> lock(m_ResultMutex);
            m_LiveOutputLog.clear();
            m_LastResult = CompilationResult();
        }

        CompilationResult result = ExecuteCompileProcess(request);
        const bool wasCancelled = m_CancelRequested.load(std::memory_order_acquire);
        if (wasCancelled) {
            result.Cancelled = true;
            result.Success = false;
        }

        {
            std::lock_guard<std::mutex> lock(m_ResultMutex);
            m_LastResult = result;
            m_Status.store(
                result.Success ? CompilerStatus::Success :
                (result.Cancelled ? CompilerStatus::Cancelled : CompilerStatus::Failed),
                std::memory_order_release
            );
        }

        return result;
    }

    CompilationResult ScriptCompiler::CompileSync() {
        return CompileSync(CreateRequest());
    }

    bool ScriptCompiler::RunSubprocess(
        const std::wstring& commandLine,
        const std::filesystem::path& workingDir,
        CompilationResult& result,
        int& outExitCode,
        bool ensureMSVCEnvironment,
        const std::filesystem::path& msvcToolchainHint,
        const std::function<void(std::string_view)>& onLine) {
        outExitCode = -1;
#ifdef _WIN32
        if (m_CancelRequested.load(std::memory_order_acquire)) {
            result.Cancelled = true;
            outExitCode = 1;
            std::lock_guard<std::mutex> lock(m_ResultMutex);
            m_LiveOutputLog += "Compilation cancelled before process creation.\n";
            return false;
        }

        std::vector<wchar_t> envBlock;
        if (ensureMSVCEnvironment) {
            std::string envError;
            envBlock = BuildMSVCChildEnvironmentBlock(msvcToolchainHint, &envError);
            if (envBlock.empty() && !envError.empty()) {
                std::lock_guard<std::mutex> lock(m_ResultMutex);
                m_LiveOutputLog += envError + "\n";
                return false;
            }
        }

        SECURITY_ATTRIBUTES sa{};
        sa.nLength = sizeof(SECURITY_ATTRIBUTES);
        sa.bInheritHandle = TRUE;
        sa.lpSecurityDescriptor = nullptr;

        HANDLE hReadPipe = nullptr;
        HANDLE hWritePipe = nullptr;
        if (!CreatePipe(&hReadPipe, &hWritePipe, &sa, 0)) {
            std::lock_guard<std::mutex> lock(m_ResultMutex);
            m_LiveOutputLog += "Failed to create I/O pipes for compiler execution.\n";
            return false;
        }
        SetHandleInformation(hReadPipe, HANDLE_FLAG_INHERIT, 0);

        STARTUPINFOW si{};
        si.cb = sizeof(STARTUPINFOW);
        si.hStdOutput = hWritePipe;
        si.hStdError = hWritePipe;
        si.dwFlags |= STARTF_USESTDHANDLES;

        PROCESS_INFORMATION pi{};
        std::wstring mutableCmd = commandLine;
        const std::wstring workingDirW = workingDir.empty() ? std::wstring{} : workingDir.wstring();

        const DWORD createFlags = CREATE_NO_WINDOW | CREATE_SUSPENDED | (envBlock.empty() ? 0u : CREATE_UNICODE_ENVIRONMENT);
        BOOL processCreated = CreateProcessW(
            nullptr,
            mutableCmd.data(),
            nullptr,
            nullptr,
            TRUE,
            createFlags,
            envBlock.empty() ? nullptr : envBlock.data(),
            workingDirW.empty() ? nullptr : workingDirW.c_str(),
            &si,
            &pi
        );

        CloseHandle(hWritePipe);

        if (!processCreated) {
            DWORD err = GetLastError();
            CloseHandle(hReadPipe);
            outExitCode = static_cast<int>(err);
            std::lock_guard<std::mutex> lock(m_ResultMutex);
            m_LiveOutputLog += "Failed to spawn compile process: error code " + std::to_string(err) + "\n";
            return false;
        }

        HANDLE processJob = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!processJob || !SetInformationJobObject(processJob, JobObjectExtendedLimitInformation, &limits, sizeof(limits)) ||
            !AssignProcessToJobObject(processJob, pi.hProcess)) {
            TerminateProcess(pi.hProcess, 1);
            if (processJob) CloseHandle(processJob);
            CloseHandle(hReadPipe);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            std::lock_guard<std::mutex> lock(m_ResultMutex);
            m_LiveOutputLog += "Failed to establish compiler process-tree ownership.\n";
            return false;
        }

        {
            std::lock_guard<std::mutex> lock(m_ProcessMutex);
            m_ProcessHandle = pi.hProcess;
            m_ProcessJobHandle = processJob;
            if (m_CancelRequested.load(std::memory_order_acquire)) {
                TerminateJobObject(processJob, 1);
            } else if (ResumeThread(pi.hThread) == static_cast<DWORD>(-1)) {
                TerminateJobObject(processJob, 1);
            }
        }

        char buffer[2048];
        DWORD bytesRead = 0;
        std::string lineAccumulator;

        for (;;) {
            DWORD available = 0;
            if (!PeekNamedPipe(hReadPipe, nullptr, 0, nullptr, &available, nullptr)) break;
            if (available == 0) {
                if (WaitForSingleObject(pi.hProcess, 20) == WAIT_OBJECT_0) break;
                continue;
            }
            if (!ReadFile(hReadPipe, buffer, std::min<DWORD>(available, sizeof(buffer) - 1), &bytesRead, nullptr) || bytesRead == 0) break;
            buffer[bytesRead] = '\0';
            std::string chunk(buffer, bytesRead);

            {
                std::lock_guard<std::mutex> lock(m_ResultMutex);
                m_LiveOutputLog += chunk;
            }

            lineAccumulator += chunk;
            size_t newlinePos = 0;
            while ((newlinePos = lineAccumulator.find('\n')) != std::string::npos) {
                std::string line = lineAccumulator.substr(0, newlinePos);
                if (!line.empty() && line.back() == '\r') line.pop_back();
                lineAccumulator.erase(0, newlinePos + 1);

                if (onLine) onLine(line);
                CompilerDiagnostic diag = ParseDiagnosticLine(line);
                if (diag.Level == CompilerDiagnostic::Severity::Error) {
                    result.ErrorCount++;
                    result.Diagnostics.push_back(std::move(diag));
                } else if (diag.Level == CompilerDiagnostic::Severity::Warning) {
                    result.WarningCount++;
                    result.Diagnostics.push_back(std::move(diag));
                }
            }
        }

        if (!lineAccumulator.empty()) {
            if (!lineAccumulator.empty() && lineAccumulator.back() == '\r') lineAccumulator.pop_back();
            if (onLine) onLine(lineAccumulator);
            CompilerDiagnostic diag = ParseDiagnosticLine(lineAccumulator);
            if (diag.Level == CompilerDiagnostic::Severity::Error) {
                result.ErrorCount++;
                result.Diagnostics.push_back(std::move(diag));
            } else if (diag.Level == CompilerDiagnostic::Severity::Warning) {
                result.WarningCount++;
                result.Diagnostics.push_back(std::move(diag));
            }
        }

        WaitForSingleObject(pi.hProcess, INFINITE);

        DWORD exitCode = 0;
        GetExitCodeProcess(pi.hProcess, &exitCode);
        CloseHandle(hReadPipe);

        {
            std::lock_guard<std::mutex> lock(m_ProcessMutex);
            m_ProcessHandle = nullptr;
            m_ProcessJobHandle = nullptr;
            CloseHandle(processJob);
            CloseHandle(pi.hProcess);
        }
        CloseHandle(pi.hThread);

        outExitCode = static_cast<int>(exitCode);
        return outExitCode == 0 && !m_CancelRequested.load(std::memory_order_acquire);
#else
        (void)commandLine;
        (void)workingDir;
        (void)result;
        (void)ensureMSVCEnvironment;
        (void)msvcToolchainHint;
        return false;
#endif
    }

    CompilationResult ScriptCompiler::ExecuteCompileProcess(const CompileRequest& request) {
        auto startTime = std::chrono::high_resolution_clock::now();
        CompilationResult result;

#ifdef _WIN32
        if (!IsSafeCmakeIdentifier(request.BuildConfig) || !IsSafeCmakeIdentifier(request.Target)) {
            result.OutputLog = "Invalid compiler configuration or target.";
            return result;
        }

        const std::wstring cmakeExe = request.CMakeExecutable.empty()
            ? std::wstring(L"cmake.exe")
            : QuoteWinArg(request.CMakeExecutable.wstring());

        bool success = false;
        int exitCode = -1;

        if (!request.ProjectScriptsDirectory.empty()) {
            if (request.OnProgress) {
                request.OnProgress(0.05f, "Building project scripts...", "Preparing CMake script project...");
            }
            std::filesystem::path generatedDir;
            std::filesystem::path buildDir;
            std::filesystem::path dllPath;
            bool needsConfigure = false;
            std::string prepError;
            if (!PrepareProjectScriptsBuild(request, generatedDir, buildDir, dllPath, needsConfigure, prepError)) {
                result.OutputLog = prepError;
                std::lock_guard<std::mutex> lock(m_ResultMutex);
                m_LiveOutputLog = prepError;
                return result;
            }

            const bool isVisualStudioGenerator =
                request.Generator.empty() || request.Generator.rfind("Visual Studio", 0) == 0;
            const std::string effectiveGenerator = !request.Generator.empty()
                ? request.Generator
                : ReadCMakeCacheGenerator(buildDir);
            const bool needsMSVCEnv = GeneratorRequiresMSVCEnvironment(effectiveGenerator);

            if (needsConfigure) {
                if (request.OnProgress) {
                    request.OnProgress(0.12f, "Building project scripts...", "Configuring CMake...");
                }
                std::wstring configCmd = cmakeExe + L" -S " + QuoteWinArg(generatedDir.wstring()) +
                                         L" -B " + QuoteWinArg(buildDir.wstring());
                if (!request.Generator.empty()) {
                    configCmd += L" -G " + QuoteWinArg(PathFromUtf8(request.Generator).wstring());
                }
                if (isVisualStudioGenerator && !request.GeneratorToolset.empty()) {
                    configCmd += L" -T " + QuoteWinArg(PathFromUtf8(request.GeneratorToolset).wstring());
                }
                if (isVisualStudioGenerator && !request.GeneratorInstance.empty()) {
                    configCmd += L" -DCMAKE_GENERATOR_INSTANCE=" + QuoteWinArg(request.GeneratorInstance.wstring());
                }
                if (!request.WindowsSDK.empty()) {
                    configCmd += L" -DCMAKE_SYSTEM_VERSION=" + QuoteWinArg(PathFromUtf8(request.WindowsSDK).wstring());
                }
                float cfgFrac = 0.0f;
                auto onCfgLine = [&](std::string_view line) {
                    if (!request.OnProgress) return;
                    std::string detail;
                    if (ParseBuildProgressLine(line, true, cfgFrac, detail)) {
                        request.OnProgress(0.12f + cfgFrac * 0.23f, "Building project scripts...", detail);
                    }
                };
                success = RunSubprocess(configCmd, request.IntermediateBuildDirectory, result, exitCode,
                    needsMSVCEnv, request.GeneratorInstance, request.OnProgress ? onCfgLine : std::function<void(std::string_view)>{});
            } else {
                success = true;
                exitCode = 0;
            }

            if (success && !m_CancelRequested.load(std::memory_order_acquire)) {
                if (request.OnProgress) {
                    request.OnProgress(0.40f, "Building project scripts...", "Compiling C++ scripts...");
                }
                const bool sanitizeUnicodeNinja = needsMSVCEnv &&
                    (PathContainsNonAscii(buildDir) || PathContainsNonAscii(generatedDir) ||
                     PathContainsNonAscii(request.ProjectScriptsDirectory));
                if (sanitizeUnicodeNinja) {
                    std::error_code depsEc;
                    std::filesystem::remove(buildDir / ".ninja_deps", depsEc);
                }
                std::wstring buildCmd = cmakeExe + L" --build " + QuoteWinArg(buildDir.wstring()) +
                                        L" --config " + PathFromUtf8(request.BuildConfig).wstring() +
                                        L" --target " + PathFromUtf8(request.Target).wstring();
                if (sanitizeUnicodeNinja) {
                    buildCmd += L" --clean-first";
                }
                float buildFrac = 0.0f;
                auto onBuildLine = [&](std::string_view line) {
                    if (!request.OnProgress) return;
                    std::string detail;
                    if (ParseBuildProgressLine(line, false, buildFrac, detail)) {
                        request.OnProgress(0.40f + buildFrac * 0.58f, "Building project scripts...", detail);
                    }
                };
                success = RunSubprocess(buildCmd, request.IntermediateBuildDirectory, result, exitCode,
                    needsMSVCEnv, request.GeneratorInstance, request.OnProgress ? onBuildLine : std::function<void(std::string_view)>{});
            }

            if (success) {
                result.OutputDllPath = dllPath;
                if (request.OnProgress) {
                    request.OnProgress(1.0f, "Building project scripts...", "Project scripts ready");
                }
            }
        } else {
            const std::filesystem::path buildDir = !request.IntermediateBuildDirectory.empty()
                ? request.IntermediateBuildDirectory
                : std::filesystem::path("build");
            const std::string effectiveGenerator = !request.Generator.empty()
                ? request.Generator
                : ReadCMakeCacheGenerator(buildDir);
            const bool needsMSVCEnv = GeneratorRequiresMSVCEnvironment(effectiveGenerator);
            std::wstring buildCmd = cmakeExe + L" --build " + QuoteWinArg(buildDir.wstring()) +
                                    L" --config " + PathFromUtf8(request.BuildConfig).wstring() +
                                    L" --target " + PathFromUtf8(request.Target).wstring();
            success = RunSubprocess(buildCmd, request.WorkspaceDirectory, result, exitCode,
                needsMSVCEnv, request.GeneratorInstance);
        }

        auto endTime = std::chrono::high_resolution_clock::now();
        std::chrono::duration<double> duration = endTime - startTime;

        result.ExitCode = exitCode;
        result.Cancelled = m_CancelRequested.load(std::memory_order_acquire);
        result.Success = success && !result.Cancelled;
        result.DurationSeconds = duration.count();

        {
            std::lock_guard<std::mutex> lock(m_ResultMutex);
            result.OutputLog = m_LiveOutputLog;
        }

        if (result.Success) {
            KITE_INFO("ScriptCompiler: [OK] Compiled target '{0}' successfully in {1:.2f}s ({2} warnings)",
                request.Target, result.DurationSeconds, result.WarningCount);
        } else if (result.Cancelled) {
            KITE_WARN("ScriptCompiler: [CANCELLED] Target '{0}' compilation was cancelled", request.Target);
        } else {
            KITE_ERROR("ScriptCompiler: [FAILED] Target '{0}' failed with exit code {1} ({2} errors, {3} warnings)",
                request.Target, result.ExitCode, result.ErrorCount, result.WarningCount);
        }

        return result;
#else
        result.Success = false;
        result.OutputLog = "ScriptCompiler is currently supported on Windows only.";
        return result;
#endif
    }

}
