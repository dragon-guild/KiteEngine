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
#include <span>

namespace Kite {
    // Publish one immutable set before the forward, visibility, shadow, picking
    // and velocity lists diverge. No pass in this contract supports a fade.
    enum class StaticRepresentation { Detail, Proxy };

    inline StaticRepresentation AppendStaticRepresentation(
            RenderWorld& world, std::span<const RenderMeshInstance> detail,
            std::span<const RenderMeshInstance> proxy, bool requestProxy, bool proxyReady,
            StaticRepresentation previous) {
        const bool useProxy = requestProxy && proxyReady && !proxy.empty();
        const auto owner = useProxy ? StaticRepresentation::Proxy : StaticRepresentation::Detail;
        const auto selected = useProxy ? proxy : detail;
        for (auto item : selected) {
            item.IsHLODProxy = useProxy;
            if (owner != previous) {
                item.PrevWorldTransform = item.WorldTransform;
                item.HasMotionHistory = false;
            }
            world.Meshes.push_back(item);
        }
        return owner;
    }
}
