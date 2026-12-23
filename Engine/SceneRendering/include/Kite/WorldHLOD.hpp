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
#include <Kite/RenderWorld.hpp>
#include <atomic>
#include <memory>

namespace Kite {
    class Scene;

    // Each stream generation owns its own sequence. Late receipts never
    // mutate the ECS, and the highest successfully submitted sequence wins.
    struct WorldHLODState {
        std::atomic<uint64_t> Submitted{0};
        uint64_t Sequence = 0;
        bool Proxy() const { return (Submitted.load() & 1) != 0; }
        bool Select(double distance, double nearEdge, double farEdge, double limit,
                    bool proxyReady, bool detailReady) const {
            if (!proxyReady || distance > limit) return false;
            if (!detailReady) return true;
            return distance >= (Proxy() ? nearEdge : farEdge);
        }
    };

    KITE_API void TrackWorldCoverage(RenderWorld& world, const std::shared_ptr<WorldHLODState>& state, bool proxy);
    KITE_API void ApplyWorldHLOD(Scene& scene, RenderWorld& world);
}
