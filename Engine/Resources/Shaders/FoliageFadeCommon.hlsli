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

#ifndef KITE_FOLIAGE_FADE_COMMON_HLSLI
#define KITE_FOLIAGE_FADE_COMMON_HLSLI

float KiteFoliageBayer4x4(uint2 pixelCoord) {
    static const float kBayer[16] = {
         0.0 / 16.0,  8.0 / 16.0,  2.0 / 16.0, 10.0 / 16.0,
        12.0 / 16.0,  4.0 / 16.0, 14.0 / 16.0,  6.0 / 16.0,
         3.0 / 16.0, 11.0 / 16.0,  1.0 / 16.0,  9.0 / 16.0,
        15.0 / 16.0,  7.0 / 16.0, 13.0 / 16.0,  5.0 / 16.0
    };
    return kBayer[((pixelCoord.y & 3u) << 2u) | (pixelCoord.x & 3u)];
}

float KiteEvaluateFoliageScaleToZero(float distanceVal, float scaleToZeroStart, float cullDistance) {
    if (!(cullDistance > 0.0)) return 1.0;
    float startVal = clamp(scaleToZeroStart, 0.0, cullDistance);
    if (distanceVal <= startVal) return 1.0;
    if (distanceVal >= cullDistance) return 0.0;
    float span = max(1e-4, cullDistance - startVal);
    return clamp(1.0 - (distanceVal - startVal) / span, 0.0, 1.0);
}

float KiteEvaluateFoliageDitherCrossFade(float distanceVal, float lodBoundary, float transitionWidth, bool outgoingLOD) {
    float halfW = max(1e-3, 0.5 * transitionWidth);
    float t = clamp((distanceVal - (lodBoundary - halfW)) / (2.0 * halfW), 0.0, 1.0);
    return outgoingLOD ? (1.0 - t) : t;
}

bool KiteShouldDiscardFoliageDither(uint2 pixelCoord, float coverage) {
    return coverage < KiteFoliageBayer4x4(pixelCoord);
}

#endif // KITE_FOLIAGE_FADE_COMMON_HLSLI
