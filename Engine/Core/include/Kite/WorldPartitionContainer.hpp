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

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Kite {

    struct WorldPartitionCellPayload {
        int32_t TileX = 0;
        int32_t TileZ = 0;
        double CellSizeMeters = 256.0;
        std::string SceneDeltaText;
        std::vector<std::string> TerrainTilePaths;
        std::vector<std::string> FoliageCellPaths;
        std::vector<uint64_t> EmbeddedSplineUUIDs;
    };

    /**
     * @brief Binary KTDC "WPAR" (.kitecell) container serialization and worker-safe VFS loading.
     */
    class WorldPartitionContainer {
    public:
        static constexpr char kDomainFourCC[4] = { 'W', 'P', 'A', 'R' };
        static constexpr char kMetaFourCC[4] = { 'M', 'E', 'T', 'A' };
        static constexpr char kDataFourCC[4] = { 'D', 'A', 'T', 'A' };
        static constexpr uint32_t kFormatVersion = 1u;

        KITE_API static bool SerializeCell(const WorldPartitionCellPayload& payload,
                                           std::vector<uint8_t>& outBytes,
                                           std::string* outError = nullptr);

        KITE_API static bool DeserializeCell(std::span<const uint8_t> bytes,
                                             WorldPartitionCellPayload& outPayload,
                                             std::string* outError = nullptr);

        KITE_API static bool WriteCellFile(const std::filesystem::path& diskPath,
                                           const WorldPartitionCellPayload& payload,
                                           std::string* outError = nullptr);

        KITE_API static bool LoadCellFromVfs(std::string_view virtualPath,
                                             WorldPartitionCellPayload& outPayload,
                                             std::string* outError = nullptr);
    };

} // namespace Kite
