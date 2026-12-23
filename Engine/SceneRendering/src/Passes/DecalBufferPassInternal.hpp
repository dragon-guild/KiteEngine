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

#include "DecalBufferPass.hpp"
#include "PassShaderUtils.hpp"
#include <Kite/RHI/RHIShaderLibrary.hpp>

#include <Kite/FileSystem.hpp>
#include <Kite/GeometryVisibilityPolicy.hpp>
#include <Kite/Log.hpp>
#include <Kite/Path.hpp>
#include <Kite/RenderBackendPolicy.hpp>
#include <Kite/VisibilityBufferData.hpp>
#include <Kite/RHI/RHIMaterial.hpp>

#include <algorithm>
#include <array>
#include <cstring>


namespace Kite::Passes::Detail {

        inline uint32_t HashDecalCorrespondenceSeed(const RenderDecalVolume& d, uint32_t fallbackIdx) {
            const uint64_t stableUuid = static_cast<uint64_t>(d.StableUUID);
            uint64_t h = (stableUuid != 0ull)
                ? stableUuid
                : (static_cast<uint64_t>(d.EntityID) | (static_cast<uint64_t>(fallbackIdx + 1u) << 32u));
            h ^= (h >> 33u);
            h *= 0xff51afd7ed558ccduLL;
            h ^= (h >> 33u);
            h *= 0xc4ceb9fe1a85ec53uLL;
            h ^= (h >> 33u);
            const uint32_t out = static_cast<uint32_t>(h ^ (h >> 32u));
            return out != 0u ? out : 1u;
        }

} // namespace Kite::Passes::Detail
