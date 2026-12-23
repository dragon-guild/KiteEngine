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

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace Kite {

/// Returns true when the given CMake generator requires MSVC developer environment
/// variables (`PATH`, `INCLUDE`, `LIB`) to already be active (e.g. Ninja, NMake).
KITE_API bool GeneratorRequiresMSVCEnvironment(std::string_view generator) noexcept;

/// Reads `CMAKE_GENERATOR:INTERNAL=...` from an existing `<buildDir>/CMakeCache.txt`.
/// Returns an empty string if the cache is absent or lacks the generator entry.
KITE_API std::string ReadCMakeCacheGenerator(const std::filesystem::path& buildDir);

/// Returns true when `path` contains any non-ASCII code point (>= 0x80).
KITE_API bool PathContainsNonAscii(const std::filesystem::path& path) noexcept;

/// Builds a multi-sz UTF-16 environment block (sorted per CreateProcessW requirements)
/// combining the current process environment with a cached Windows MSVC x64 `vcvars64.bat`
/// environment when `INCLUDE`, `LIB`, or `cl.exe` is not yet configured.
/// Returns an empty vector when the current process environment already supports MSVC builds.
/// Check `*outError` when deciding if resolution failed.
KITE_API std::vector<wchar_t> BuildMSVCChildEnvironmentBlock(
    const std::filesystem::path& toolchainHint = {},
    std::string* outError = nullptr);

/// Populates missing MSVC x64 developer environment variables in the current process
/// so direct subprocess invocations such as `std::system("cmake ...")` succeed.
bool EnsureMSVCEnvironmentInCurrentProcess(
    const std::filesystem::path& toolchainHint = {},
    std::string* outError = nullptr);

} // namespace Kite
