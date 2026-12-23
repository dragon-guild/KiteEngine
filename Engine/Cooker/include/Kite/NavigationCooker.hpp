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
#include <Kite/NavigationGeometryAdapter.hpp>
#include <Kite/CryptoHash.hpp>
#include <Kite/Types.hpp>

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace Kite {

    struct NavMeshCookResult {
        bool Succeeded = false;
        std::vector<uint8_t> CookedBytes;
        uint64_t SceneGeometryHash = 0;
        uint64_t ExternalProviderHash = 0;
        uint64_t ConfigAndLinksHash = 0;
        uint32_t TotalTiles = 0;
        uint32_t AgentLayerCount = 0;
        std::string ErrorMessage;
    };

    class NavigationCooker {
    public:
        static constexpr u32 ProducerSchemaVersion = 1;
        static constexpr u32 ProducerToolVersion = 1;

        [[nodiscard]] static SHA256Digest ComputeNavMeshProductKey(uint64_t sceneUUID,
                                                                   uint64_t volumeUUID,
                                                                   const std::string& normalizedScenePath,
                                                                   uint64_t sceneGeometryHash,
                                                                   uint64_t configAndLinksHash,
                                                                   const SHA256Digest& cookProfileHash);

        [[nodiscard]] static NavMeshCookResult CookVolumeToKTDC(const ExtractedNavVolume& volume,
                                                                const SHA256Digest* explicitProductKey = nullptr);

        [[nodiscard]] static bool ValidatePrebakedNavMesh(std::span<const uint8_t> ktdcBytes,
                                                          const ExtractedNavVolume& volume,
                                                          bool requireExternalProviders,
                                                          std::string* outError = nullptr);
    };

} // namespace Kite
