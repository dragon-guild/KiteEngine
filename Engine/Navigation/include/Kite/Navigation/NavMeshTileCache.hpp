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
#include <Kite/Navigation/NavTypes.hpp>

#include <cstdint>
#include <memory>
#include <span>
#include <string>

namespace Kite::Navigation {

    struct NavMeshTileCacheInternal;

    class KITE_API NavMeshTileCache {
    public:
        NavMeshTileCache();
        ~NavMeshTileCache();

        NavMeshTileCache(const NavMeshTileCache&) = delete;
        NavMeshTileCache& operator=(const NavMeshTileCache&) = delete;
        NavMeshTileCache(NavMeshTileCache&&) noexcept;
        NavMeshTileCache& operator=(NavMeshTileCache&&) noexcept;

        bool InitializeFromLayer(const NavMeshLayerData& layerData,
                                 std::span<const NavOffMeshLinkInput> offMeshLinks,
                                 std::string* outError = nullptr);

        bool ReplaceTiles(std::span<const NavBakeTileData> tiles,
                          std::string* outError = nullptr);

        void Clear();

        [[nodiscard]] bool IsInitialized() const noexcept;
        [[nodiscard]] bool IsDynamicTileCache() const noexcept;
        [[nodiscard]] uint32_t GetAgentTypeId() const noexcept;
        [[nodiscard]] uint32_t GetLoadedTileCount() const noexcept;
        [[nodiscard]] uint32_t GetPolygonCount() const noexcept;
        [[nodiscard]] uint64_t GetResidentMemoryBytes() const noexcept;

        void AddOrUpdateObstacle(uint64_t obstacleId, const NavObstacleDesc& desc);
        void RemoveObstacle(uint64_t obstacleId);
        [[nodiscard]] NavTileUpdateStats TickUpdates(float dt, uint32_t maxTileRebuildsPerTick = 4);

        [[nodiscard]] uint32_t GetActiveObstacleCount() const noexcept;
        void AppendObstacleDebugLines(std::vector<NavDebugLine>& outLines) const;

    private:
        friend struct NavMeshTileCacheInternal;
        struct Impl;
        std::unique_ptr<Impl> m_Impl;
    };

} // namespace Kite::Navigation
