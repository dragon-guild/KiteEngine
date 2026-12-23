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

#include <Kite/ResolvedSurface.hpp>
#include <Kite/RHI/RHIBindless.hpp>
#include <glm/gtc/packing.hpp>
#include <algorithm>
#include <cmath>

namespace Kite::Passes::Detail {
    template<class Register>
    void BindDetailNormal(const ResolvedSurface& surface, uint32_t shadingMode,
                          Register&& regSlot, uint32_t whiteIndex, uint32_t& texFlags,
                          RHI::GPUBindlessMaterialRecord& gpRec) {
        using namespace Kite::RHI;
        // Non-sheen PBR has three unused words. Keep .w for cutout and the record ABI intact.
        // Bit 15 tags the union. Each descriptor needs 11 bits, leaving 10 for strength.
        if (!surface.SheenEnabled && surface.ShadingModelUE != MaterialShadingModel::TwoSidedFoliage &&
            shadingMode >= 5u && surface.DetailNormalStrength > 0.f &&
            (surface.TextureFlags & (1u << static_cast<unsigned>(RHITextureSlot::DetailNormal)))) {
            static_assert(kBindlessMaxTextures2D <= 2048);
            const auto detail = regSlot(RHITextureSlot::DetailNormal, 0u, 0u);
            if (detail >= 4u) {
                const auto mask = regSlot(RHITextureSlot::DetailMask, 0u, whiteIndex);
                const auto gain = uint32_t(std::lround(std::min(7.9921875f, surface.DetailNormalStrength) * 128.f));
                texFlags |= 1u << 15;
                gpRec.SheenAndSSS.x = glm::uintBitsToFloat(detail | (mask << 11) | (gain << 22));
                gpRec.SheenAndSSS.y = glm::uintBitsToFloat(glm::packHalf2x16(surface.DetailUVScale));
                gpRec.SheenAndSSS.z = glm::uintBitsToFloat(glm::packHalf2x16(surface.DetailUVOffset));
            }
        }
    }
}
