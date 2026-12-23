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
#include <Kite/WorldPartitionContainer.hpp>
#include <Kite/CryptoHash.hpp>

namespace Kite {
    // WPAR v2 carries the v1 scene/terrain/foliage/spline payload in a
    // checksummed section. Only a matching manifest may activate the result.
    struct LiveWorldCell {
        uint64_t World = 0, Revision = 0;
        uint32_t Layer = 0;
        double Min[3]{}, Max[3]{};
        SHA256Digest Source;
        std::string HLODAssetPath;
        std::vector<uint64_t> Roots;
        std::vector<std::string> Dependencies;
        WorldPartitionCellPayload Payload;
    };

    struct WorldCellContainer {
        KITE_API static bool Encode(const LiveWorldCell&, std::vector<uint8_t>&, std::string& error);
        KITE_API static bool Decode(std::span<const uint8_t>, LiveWorldCell&, std::string& error);
    };
}
