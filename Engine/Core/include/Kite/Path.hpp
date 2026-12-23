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
#include <filesystem>
#include <string>
#include <string_view>
namespace Kite {
inline std::string PathToUtf8(const std::filesystem::path& path) {
    const auto bytes = path.generic_u8string(); return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}
inline std::filesystem::path PathFromUtf8(std::string_view text) { return std::filesystem::u8path(text.begin(), text.end()); }
}
