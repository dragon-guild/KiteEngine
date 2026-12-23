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
#include <Kite/AssetMetadata.hpp>
#include <filesystem>
#include <string>

namespace Kite {
    // Reads/writes identity inside an Engine-owned asset file. There is no sidecar path.
    class AssetMetadataSerializer {
    public:
        static bool IsNativeAsset(const std::filesystem::path& path);
        static bool Serialize(const std::filesystem::path& assetPath, const AssetMetadata& metadata, std::string* error = nullptr);
        static bool Deserialize(const std::filesystem::path& assetPath, AssetMetadata& metadata, std::string* error = nullptr);
    };
}
