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
#include <Kite/UUID.hpp>
#include <Kite/AssetTypes.hpp>
#include <filesystem>
#include <cstdint>
#include <string>

namespace Kite {

    struct AssetDiagnostic {
        enum class Level {
            Info,
            Warning,
            Error
        };

        Level Severity = Level::Error;
        std::string Message;
        std::filesystem::path AssetPath;
        UUID AssetUUID{ 0 };
    };

    struct AssetMetadata {
        UUID Handle{ 0 };
        AssetType Type = AssetType::None;
        std::filesystem::path FilePath;
        uint32_t Version = 1;

        bool IsValid() const {
            return Type != AssetType::None && !FilePath.empty(); // Raw resources are identified by path, not UUID.
        }

        operator bool() const {
            return IsValid();
        }
    };

}
