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
#include <Kite/WorldManifest.hpp>
#include <functional>
#include <map>

namespace Kite {
    struct WorldBuild {
        WorldManifest Manifest;
        std::string Root;
        std::map<std::string, std::vector<uint8_t>> Files;
    };

    class DerivedCacheStore;
    struct WorldPartitionBuilder {
        static bool Build(std::string_view text, WorldBuild& result, std::string& error,
                          const std::function<bool(std::string_view)>& pluginAvailable = {},
                          DerivedCacheStore* cache = nullptr);
    };
}
