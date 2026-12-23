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

#include <Kite/AnimationClip.hpp>
#include <Kite/Export.hpp>
#include <Kite/Skeleton.hpp>

#include <cmath>
#include <cstdint>
#include <string>

namespace Kite {

    enum class DistanceCurveBakeMode : uint32_t {
        Auto = 0,
        FromStart = 1,
        ToStop = 2,
        Pivot = 3
    };

    struct DistanceCurveBakeOptions {
        std::string CurveName = "Distance";
        std::string RootBoneName = "root";
        DistanceCurveBakeMode Mode = DistanceCurveBakeMode::Auto;
        float StopDistanceEpsilonMeters = 0.005f;
        float PositionScaleOverride = 0.0f; // <= 0 derives scale from skeleton ancestor bind transforms
    };

    /// Pure-CPU Distance Matching utilities and root-motion curve baker.
    class DistanceMatching {
    public:
        /// Exact stopping distance for constant deceleration: d = v^2 / (2a).
        inline static float ComputeStoppingDistance(float horizontalSpeed, float groundDeceleration) noexcept {
            if (!std::isfinite(horizontalSpeed) || !std::isfinite(groundDeceleration) ||
                horizontalSpeed <= 1e-4f || groundDeceleration <= 1e-4f) {
                return 0.0f;
            }
            return (horizontalSpeed * horizontalSpeed) / (2.0f * groundDeceleration);
        }

        /// Piecewise-linear inverse lookup on a monotonic non-decreasing distance curve.
        /// Always returns the leading edge of any flat plateau (e.g. exact t_stop for 0.0f on Stop clips).
        KITE_API static float FindTimeForDistance(const AnimationFloatCurve& curve, float targetDistance) noexcept;

        /// Returns the leading-edge time where the curve crosses 0.0f (stop plant or pivot apex).
        KITE_API static float FindZeroCrossingTime(const AnimationFloatCurve& curve) noexcept;

        /// Bakes a monotonic meter-unit float distance curve from a clip's root bone translation keys.
        KITE_API static bool BakeDistanceCurve(const AnimationClip& clip,
                                               const Skeleton* skeleton,
                                               const DistanceCurveBakeOptions& options,
                                               AnimationFloatCurve& outCurve,
                                               std::string* outDiagnostic = nullptr);
    };

} // namespace Kite
