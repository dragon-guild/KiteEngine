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
#include <Kite/WorldPartitionDocument.hpp>
#include <Kite/CryptoHash.hpp>

namespace Kite {
    // World and revision belong to the enclosing manifest.
    struct WorldCellKey {
        WorldTileCoord Tile;
        uint8_t Layer = 0;
        bool operator==(const WorldCellKey&) const = default;
        bool operator<(const WorldCellKey& b) const {
            return Tile == b.Tile ? Layer < b.Layer : Tile < b.Tile;
        }
    };

    struct WorldDependency {
        std::string Path;
        uint64_t Bytes = 0;
        bool Required = true;
        bool operator==(const WorldDependency&) const = default;
    };

    struct WorldCellSpec {
        WorldCellKey Key;
        glm::dvec3 Min{}, Max{};
        std::string Path;
        uint64_t Bytes = 0, ExpandedBytes = 0;
        // Per-cell source revision permits reuse across world manifest revisions.
        uint64_t ContentRevision = 0;
        SHA256Digest Hash;
        std::vector<WorldDependency> Dependencies;
        std::vector<uint64_t> Roots;
    };

    struct WorldManifest {
        WorldPartitionDocument Document;
        uint64_t Revision = 0;
        std::vector<WorldCellSpec> Cells;
    };
}
