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

namespace Kite {
    // The group root can carry policy even when it has no renderable geometry.
    struct WorldPartitionGroupComponent {
        uint32_t WorldPartitionLayer = 0;
        WorldSavePolicy SavePolicy = WorldSavePolicy::ResetOnUnload;
    };

    // Generated static proxy metadata. Bounds are relative to LocalOrigin.
    // Coverage, visibility, residency handles and fences belong to runtime state.
    struct HLODProxyComponent {
        uint64_t SourceGroup = 0;
        WorldTileCoord Tile{};
        int32_t Tier = 0;
        glm::dvec3 LocalOrigin{ 0.0 };
        glm::vec3 BoundsMin{ 0.0f };
        glm::vec3 BoundsMax{ 0.0f };
        std::string ProxyAsset;
        uint64_t SourceHash = 0;

        bool operator==(const HLODProxyComponent&) const = default;
    };
}
