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

#include <Kite/ClusterDAGData.hpp>

namespace Kite::Detail {
    // Reserve before the first material is packed. Reserve the entire object's
    // submesh group even when later material eligibility removes some inputs.
    struct DAGAdmission {
        uint32_t Inputs, Queue, Draws;
        uint32_t Requested = 0, Fallback = 0;

        static uint64_t InstancedDrawsPerInstance(uint64_t hierarchyBytes, uint32_t indexCount) noexcept {
            const bool hasHier = (hierarchyBytes >= 64ull);
            const uint64_t discrete = std::max<uint64_t>(1ull, (static_cast<uint64_t>(indexCount) + 62ull) / 63ull);
            return hasHier ? 6ull : std::min<uint64_t>(8ull, discrete);
        }

        bool Reserve(uint32_t count, uint64_t hierarchyBytes, uint32_t indexCount) {
            Requested += count;
            const uint64_t discrete = (uint64_t(indexCount) + 62u) / 63u;
            const uint64_t nodes = hierarchyBytes / sizeof(GPUClusterDAGNode);
            const uint64_t draws = std::max({uint64_t{1}, discrete, nodes});
            // A node record is larger than a tri chunk. The byte bound covers
            // intermediate BVH nodes, CDAG chunk entries and leaves.
            const uint64_t queue = std::max(uint64_t{1}, nodes);
            if (!count || count > Inputs || draws > Draws / count || queue > Queue / count) {
                Fallback += count;
                return false;
            }
            Inputs -= count;
            Draws -= uint32_t(draws * count);
            Queue -= uint32_t(queue * count);
            return true;
        }

        bool ReserveDeformedCBVH(uint32_t count, uint32_t clusterCount, uint32_t bvhNodeCount) {
            Requested += count;
            const uint64_t draws = std::max<uint64_t>(1ull, clusterCount);
            const uint64_t queue = std::max<uint64_t>(1ull, bvhNodeCount) * static_cast<uint64_t>(count);
            if (!count || count > Inputs || draws > Draws || queue > Queue) {
                Fallback += count;
                return false;
            }
            Inputs -= count;
            Draws -= static_cast<uint32_t>(draws);
            Queue -= static_cast<uint32_t>(queue);
            return true;
        }

        bool ReserveInstanced(uint32_t count, uint64_t hierarchyBytes, uint32_t indexCount) {
            Requested += count;
            const bool hasHier = (hierarchyBytes >= 64ull);
            const uint64_t draws = InstancedDrawsPerInstance(hierarchyBytes, indexCount);
            const uint64_t queue = hasHier ? 4ull : 1ull;
            if (!count || count > Inputs || draws > Draws / count || queue > Queue / count) {
                Fallback += count;
                return false;
            }
            Inputs -= count;
            Draws -= uint32_t(draws * count);
            Queue -= uint32_t(queue * count);
            return true;
        }
    };
}
