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

#ifndef KITE_THIN_TRANSLUCENT_COMMON_INCLUDED
#define KITE_THIN_TRANSLUCENT_COMMON_INCLUDED

// =============================================================================
// KiteEngine - Shared ThinTranslucent Dual-Source Math (M53 S18)
// Zero-binding pure HLSL shared across MaterialSurface, ForwardPBR, and
// SurfaceLightingCommon.
// =============================================================================

struct ThinTranslucentDualOutput {
#if defined(__spirv__)
    [[vk::location(0)]] [[vk::index(0)]] float4 Color0 : SV_Target0;
    [[vk::location(0)]] [[vk::index(1)]] float4 Color1 : SV_Target1;
#else
    float4 Color0 : SV_Target0;
    float4 Color1 : SV_Target1;
#endif
};

float KiteEvaluateThinTranslucentF0(float ior) {
    float clampedIOR = (ior > 1.0001) ? clamp(ior, 1.0001, 3.0) : 1.5;
    float f0Root = (clampedIOR - 1.0) / (clampedIOR + 1.0);
    return f0Root * f0Root;
}

float3 KiteEvaluateThinTranslucentTransmittance(
    float3 transmittanceColor,
    float opacity,
    float metallic,
    float ior,
    float NdotV) {
    float clampedIOR = (ior > 1.0001) ? clamp(ior, 1.0001, 3.0) : 1.5;
    float cosI = clamp(NdotV, 0.001, 1.0);
    float sin2I = max(0.0, 1.0 - cosI * cosI);
    float invEta = 1.0 / clampedIOR;
    float cosT = sqrt(max(1.0 - invEta * invEta * sin2I, 0.05));
    float pathLength = 1.0 / cosT;

    float F0 = KiteEvaluateThinTranslucentF0(clampedIOR);
    float fresnel = F0 + (1.0 - F0) * pow(1.0 - cosI, 5.0);

    float3 safeTint = saturate(transmittanceColor);
    float3 eps = float3(1e-4, 1e-4, 1e-4);
    float3 tinted = pow(max(safeTint, eps), pathLength) * step(eps, safeTint);
    return tinted * (1.0 - saturate(opacity)) * (1.0 - saturate(metallic)) * saturate(1.0 - fresnel);
}

float KiteThinTranslucentScalarTransmittance(float3 transmittance) {
    return saturate(dot(max(transmittance, float3(0.0, 0.0, 0.0)), float3(0.2126, 0.7152, 0.0722)));
}

#endif // KITE_THIN_TRANSLUCENT_COMMON_INCLUDED
