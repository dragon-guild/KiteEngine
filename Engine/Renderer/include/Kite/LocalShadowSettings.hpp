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
#include <cstdint>

namespace Kite {
    enum class AreaLightShape : uint8_t {
        Rectangle = 0,
        Disk = 1
    };

    enum class AreaLightShadowPolicy : uint8_t {
        UnshadowedAnalyticLTC = 0,
        VSMSoftArea           = 1,
        AreaLightRTShadow     = 2 // M16 RT upgrade seam (falls back to VSMSoftArea when RT is off)
    };

    inline constexpr AreaLightShadowPolicy ResolveEffectiveAreaLightShadowPolicy(
        AreaLightShadowPolicy authored,
        bool vsmActive) noexcept {
        if (authored == AreaLightShadowPolicy::UnshadowedAnalyticLTC) {
            return AreaLightShadowPolicy::UnshadowedAnalyticLTC;
        }
        return vsmActive ? AreaLightShadowPolicy::VSMSoftArea
                         : AreaLightShadowPolicy::UnshadowedAnalyticLTC;
    }

    inline constexpr const char* AreaLightShadowPolicyName(AreaLightShadowPolicy policy) noexcept {
        switch (policy) {
            case AreaLightShadowPolicy::UnshadowedAnalyticLTC: return "UnshadowedAnalyticLTC";
            case AreaLightShadowPolicy::VSMSoftArea:           return "VSMSoftArea";
            case AreaLightShadowPolicy::AreaLightRTShadow:     return "AreaLightRTShadow";
            default:                                           return "UnshadowedAnalyticLTC";
        }
    }

    struct LocalShadowSettings {
        bool CastShadows = true;
        // Receiver offsets in world units, independent of perspective depth.
        float Bias = .002f, SlopeBias = .005f, NormalBias = .01f;
        float FilterRadius = 1.f, NearPlane = .05f;
    };
}
