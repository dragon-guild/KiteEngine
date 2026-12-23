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

#include <Kite/VisibilityBufferPass.hpp>
#include <Kite/VisBufferInlineShaders.hpp>
#include <Kite/GPUInstanceData.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHIVertexLayout.hpp>
#include <Kite/RHI/RHIShaderLibrary.hpp>
#include <Kite/JobSystem.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <unordered_set>


namespace Kite::Detail {

        inline uint64_t MakeRasterPSOKey(nri::Format depthFormat, CullMode cullMode, bool reverseWinding, bool indirectLookupStream) {
            uint64_t key = static_cast<uint64_t>(depthFormat);
            key |= (static_cast<uint64_t>(cullMode) << 16u);
            key |= (static_cast<uint64_t>(reverseWinding ? 1u : 0u) << 24u);
            key |= (static_cast<uint64_t>(indirectLookupStream ? 1u : 0u) << 25u);
            return key;
        }

        inline uint64_t MakeMeshRasterPSOKey(nri::Format depthFormat, CullMode cullMode, bool reverseWinding) {
            uint64_t key = static_cast<uint64_t>(depthFormat);
            key |= (static_cast<uint64_t>(cullMode) << 16u);
            key |= (static_cast<uint64_t>(reverseWinding ? 1u : 0u) << 24u);
            return key;
        }

} // namespace Kite::Detail
