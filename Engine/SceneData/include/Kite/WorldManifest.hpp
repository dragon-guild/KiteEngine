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
#include <Kite/WorldCell.hpp>

namespace Kite {
    struct WorldManifestCodec {
        KITE_API static std::string Path(uint64_t world);
        KITE_API static std::string CellPath(uint64_t world, WorldCellKey key);
        KITE_API static std::string Encode(const WorldManifest& manifest);
        KITE_API static bool Decode(std::string_view data, const WorldPartitionDocument& doc,
                                    WorldManifest& out, std::string& error);
    };
}
