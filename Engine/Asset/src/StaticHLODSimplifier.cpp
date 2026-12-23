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

#include <Kite/StaticHLODSimplifier.hpp>
#include <meshoptimizer.h>

namespace Kite {
    size_t SimplifyStaticHLOD(std::span<const StaticHLODVertex> vertices,
        std::span<const uint32_t> indices, size_t target, float limit, std::vector<uint32_t>& reduced, float& metric) {
        if (vertices.empty() || indices.empty() || indices.size() % 3 || !target || !(limit >= 0)) return 0;
        for (auto i : indices) if (i >= vertices.size()) return 0;
        constexpr float weights[]{1,1,1, 0.5f,0.5f,0.5f,1, 1,1};
        reduced.resize(indices.size());
        return meshopt_simplifyWithAttributes(reduced.data(), indices.data(), indices.size(),
            &vertices[0].Position.x, vertices.size(), sizeof(StaticHLODVertex),
            &vertices[0].Normal.x, sizeof(StaticHLODVertex), weights, std::size(weights), nullptr,
            3 * target, limit, meshopt_SimplifyLockBorder | meshopt_SimplifyErrorAbsolute, &metric);
    }
}
