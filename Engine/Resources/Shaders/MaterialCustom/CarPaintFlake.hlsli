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

#ifndef KITE_MATERIAL_CUSTOM_CAR_PAINT_FLAKE_HLSLI
#define KITE_MATERIAL_CUSTOM_CAR_PAINT_FLAKE_HLSLI

// Procedural micro-flake helper allowlisted for CustomHLSL material nodes.
float3 KiteEvalCarPaintFlake(float2 uv, float flakeDensity, float flakeIntensity, out float outSparkle)
{
    float2 cell = floor(uv * max(flakeDensity, 1.0));
    float h0 = frac(sin(dot(cell, float2(127.1, 311.7))) * 43758.5453);
    float h1 = frac(sin(dot(cell, float2(269.5, 183.3))) * 43758.5453);
    float sparkle = saturate(smoothstep(0.65, 1.0, h0)) * saturate(flakeIntensity);
    outSparkle = sparkle;
    float3 flakeTint = float3(0.45 + 0.55 * h0, 0.35 + 0.55 * h1, 0.85);
    return flakeTint * sparkle;
}

#endif // KITE_MATERIAL_CUSTOM_CAR_PAINT_FLAKE_HLSLI
