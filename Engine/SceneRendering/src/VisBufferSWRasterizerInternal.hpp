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

#include <Kite/VisBufferSWRasterizer.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHIShaderLibrary.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <vector>

namespace Kite::Detail {
    // Match the indirect layout in BVHTraverseLevel. At the maximum draw
    // budget this needs 8192 rows, with at most 63 padded groups at the end.
    inline void DispatchRasterGroups(RHI::RHICommandBuffer& commands, uint32_t count) {
        if (count > 65535u) commands.Dispatch(64u, 1u + (count - 1u) / 64u, 1u);
        else if (count) commands.Dispatch(count, 1u, 1u);
    }

    inline uint32_t RasterGroupLimit(const VisBufferSWDispatchInputs& in) {
        if (!in.UseIndirectQueue) return in.ClusterCount;
        const auto capacity = in.SWClusterQueue->GetSize() / sizeof(uint32_t);
        return uint32_t(std::min<uint64_t>(capacity, in.ClusterCount ? in.ClusterCount : UINT32_MAX));
    }
}

