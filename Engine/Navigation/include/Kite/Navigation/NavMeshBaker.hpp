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
#include <Kite/JobSystem.hpp>
#include <Kite/Navigation/NavGeometryBuilder.hpp>
#include <Kite/Navigation/NavTypes.hpp>

#include <glm/glm.hpp>

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace Kite::Navigation {

    struct NavBakeOptions {
        bool EnableDynamicObstacles = true;
        /// 0 = use all JobSystem workers; 1 = force single-threaded deterministic execution.
        uint32_t MaxWorkerThreads = 0;
        std::array<float, 64> DefaultAreaCosts = []() {
            std::array<float, 64> costs{};
            costs.fill(1.0f);
            costs[0] = 0.0f;
            return costs;
        }();
        std::vector<SurfaceAreaRule> SurfaceRules;
    };

    struct NavBakeProgress {
        std::atomic<uint32_t> CompletedTiles{0};
        std::atomic<uint32_t> TotalTiles{0};
        std::atomic<bool> Finished{false};
        std::atomic<bool> Cancelled{false};
        std::atomic<bool> Succeeded{false};
    };

    struct NavBakeResult {
        bool Succeeded = false;
        bool Cancelled = false;
        std::string ErrorMessage;
        NavMeshAssetData AssetData;
    };

    struct NavAsyncBakeHandle {
        std::shared_ptr<NavBakeProgress> Progress;
        Kite::JobHandle Job;
    };

    class KITE_API NavMeshBaker {
    public:
        [[nodiscard]] static NavBakeResult BakeSync(
            const NavGeometryInput& input,
            std::span<const NavAgentProfile> profiles,
            const NavBakeOptions& options = {},
            const Kite::OwnerToken& cancelToken = Kite::OwnerToken::Global(),
            std::shared_ptr<NavBakeProgress> progress = nullptr);

        [[nodiscard]] static NavAsyncBakeHandle BakeAsync(
            NavGeometryInput input,
            std::vector<NavAgentProfile> profiles,
            NavBakeOptions options,
            const Kite::OwnerToken& ownerToken,
            std::function<void(NavBakeResult)> onMainThreadComplete);

        static bool RebuildDirtyTiles(
            const NavGeometryInput& input,
            const NavAgentProfile& profile,
            const NavBakeOptions& options,
            const glm::vec3& dirtyMin,
            const glm::vec3& dirtyMax,
            std::vector<NavBakeTileData>& outTiles,
            std::string* outError = nullptr,
            const Kite::OwnerToken& cancelToken = Kite::OwnerToken::Global());
    };

} // namespace Kite::Navigation
