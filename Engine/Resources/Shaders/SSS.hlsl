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

// =============================================================================
// SSS.hlsl - Screen-Space Separable Subsurface Scattering (M15-U9-04, U9-05)
// Separable horizontal & vertical bilateral diffusion with depth, normal and
// material boundary rejection, followed by crisp specular recombination.
// Unified HLSL 2021 for D3D12 (DXIL) and Vulkan 1.3 (SPIR-V).
// =============================================================================

#include "KiteDepthCommon.hlsli"
#include "SubsurfaceProfileCommon.hlsli"

cbuffer SSSConstants : register(b0, space0) {
    float4x4 u_InvProjection;       // 64 bytes
    float4   u_ScreenSize;          // 16 bytes: (width, height, 1/width, 1/height)
    float4   u_DirectionAndProj;    // 16 bytes: (dirX, dirY, projScale, worldRadiusScale)
    float4   u_SSSParams;           // 16 bytes: (maxRadiusShortSideFraction, depthRejectScale, normalMinDot, linearHDR)
    float4   u_Reserved[9];         // 144 bytes -> Total 256 bytes (CBV aligned)
};

Texture2D        u_InputDiffuse     : register(t0, space1);
Texture2D<float> u_DepthTex         : register(t1, space1);
Texture2D        u_NormalTex        : register(t2, space1);
Texture2D        u_ControlTex       : register(t3, space1);
Texture2D        u_SceneColorTex    : register(t4, space1);
Texture2D        u_CrispTex         : register(t5, space1);
Texture2D<float4> u_ProfileAtlasTex : register(t6, space1);
SamplerState     u_LinearSampler    : register(s0, space1);
SamplerState     u_PointSampler     : register(s1, space1);

struct VSOutput {
    float4 PositionCS : SV_Position;
    float2 TexCoord   : TEXCOORD0;
};

VSOutput VSMain(uint vertexID : SV_VertexID) {
    VSOutput output;
    float2 uv = float2((vertexID << 1) & 2, vertexID & 2);
    output.TexCoord = uv;
    output.PositionCS = float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    return output;
}

float LinearizeViewDepth(float depth) {
    float4 viewH = mul(u_InvProjection, float4(0.0, 0.0, clamp(depth, 1e-6, 1.0), 1.0));
    return abs(viewH.z / max(abs(viewH.w), 1e-6));
}

float3 SafeNormalizeNormal(float3 n) {
    float lenSq = dot(n, n);
    return lenSq > 1e-8 ? (n * rsqrt(lenSq)) : float3(0.0, 0.0, 1.0);
}

float ComputeBoundaryWeight(
    float centerDepth,
    float3 centerNormal,
    float4 centerControl,
    float sampleDepth,
    float3 sampleNormal,
    float4 sampleControl) {
    // Active SSS check & material profile match (rejects stone/metal/different SSS neighbors).
    if (sampleControl.a <= 0.001) {
        return 0.0;
    }
    float colorDiff = length(centerControl.rgb - sampleControl.rgb);
    float radiusDiff = abs(centerControl.a - sampleControl.a) / max(max(centerControl.a, sampleControl.a), 0.1);
    if (colorDiff > 0.08 || radiusDiff > 0.15) {
        return 0.0;
    }

    // Silhouette / depth-jump rejection in view-space world units.
    float depthDelta = abs(centerDepth - sampleDepth);
    float maxAllowedDepthStep = max(u_SSSParams.y * max(centerControl.a, 0.05), 0.05);
    if (depthDelta > maxAllowedDepthStep) {
        return 0.0;
    }
    float depthWeight = exp(-depthDelta * (3.0 / maxAllowedDepthStep));

    // Normal discontinuity rejection to stop cross-face crease/edge bleed.
    float ndot = dot(centerNormal, sampleNormal);
    float normalMinDot = u_SSSParams.z;
    if (ndot < normalMinDot) {
        return 0.0;
    }
    float normalWeight = pow(saturate((ndot - normalMinDot) / max(1.0 - normalMinDot, 1e-4)), 2.0);

    return depthWeight * normalWeight;
}

float3 EvaluateSeparableSSS(float2 uv, float4 centerControl, float4 centerSample, float centerKeyHi) {
    float3 centerDiffuse = centerSample.rgb;
    float radiusWorld = clamp(centerControl.a, 0.0, 16.0);
    if (radiusWorld <= 0.001) {
        return centerDiffuse;
    }

    float centerRawDepth = u_DepthTex.SampleLevel(u_PointSampler, uv, 0.0);
    if (KiteIsSkyDepth(centerRawDepth)) {
        return centerDiffuse;
    }
    float centerDepth = LinearizeViewDepth(centerRawDepth);
    float3 centerNormal = SafeNormalizeNormal(u_NormalTex.SampleLevel(u_PointSampler, uv, 0.0).xyz);

    // Project SSS world radius into UV blur footprint, bounded cleanly on screen.
    float projectionW = (u_Reserved[0].x > 0.5) ? max(centerDepth, 0.1) : 1.0;
    float axisTexel = dot(u_DirectionAndProj.xy, u_ScreenSize.zw);
    float maxRadiusPixels = u_SSSParams.x * min(u_ScreenSize.x, u_ScreenSize.y);
    float uvRadius = min(radiusWorld * u_DirectionAndProj.w * u_DirectionAndProj.z / projectionW,
                         maxRadiusPixels * axisTexel);
    if (uvRadius <= axisTexel * 0.25) {
        return centerDiffuse;
    }

    // 11-tap symmetric separable Gaussian kernel with per-channel scatter profile.
    float2 dirStep = u_DirectionAndProj.xy * uvRadius * 0.2; // * (1/5) across [-5..+5]
    float3 scatterStrength = saturate(centerControl.rgb);

    float3 accumColor = centerDiffuse;
    float3 accumWeight = float3(1.0, 1.0, 1.0);

    [unroll]
    for (int i = -5; i <= 5; ++i) {
        if (i == 0) continue;
        float t = float(i) * 0.2; // Normalized [-1..1]
        float gaussW = exp(-3.0 * t * t);
        float2 sampleUV = clamp(uv + dirStep * float(i), u_ScreenSize.zw * 0.5, 1.0 - u_ScreenSize.zw * 0.5);

        float sampleRawDepth = u_DepthTex.SampleLevel(u_PointSampler, sampleUV, 0.0);
        if (KiteIsSkyDepth(sampleRawDepth)) continue;
        float sampleDepth = LinearizeViewDepth(sampleRawDepth);
        float3 sampleNormal = SafeNormalizeNormal(u_NormalTex.SampleLevel(u_PointSampler, sampleUV, 0.0).xyz);
        float4 sampleControl = u_ControlTex.SampleLevel(u_PointSampler, sampleUV, 0.0);

        float bilateral = ComputeBoundaryWeight(centerDepth, centerNormal, centerControl,
                                                sampleDepth, sampleNormal, sampleControl);
        if (bilateral <= 1e-5) continue;

        float4 sampleDiffuse = u_InputDiffuse.SampleLevel(u_PointSampler, sampleUV, 0.0);
        float sampleKeyHi = u_CrispTex.SampleLevel(u_PointSampler, sampleUV, 0.0).a;
        if (sampleDiffuse.a != centerSample.a || sampleKeyHi != centerKeyHi) continue;

        float3 tapW = (gaussW * bilateral) * scatterStrength;
        accumColor += sampleDiffuse.rgb * tapW;
        accumWeight += tapW;
    }

    return accumColor / max(accumWeight, float3(1e-4, 1e-4, 1e-4));
}

float ComputeProfileBoundaryWeight(
    float centerDepth,
    float3 centerNormal,
    uint centerProfileIdx,
    float maxDistMeters,
    float sampleDepth,
    float3 sampleNormal,
    float4 sampleControl) {
    if (!KiteIsSubsurfaceProfileControl(sampleControl)) {
        return 0.0;
    }
    if (KiteDecodeSubsurfaceProfileIndexFromControl(sampleControl) != centerProfileIdx) {
        return 0.0;
    }
    float depthDelta = abs(centerDepth - sampleDepth);
    float maxAllowedDepthStep = max(maxDistMeters * 2.5, 0.05);
    if (depthDelta > maxAllowedDepthStep) {
        return 0.0;
    }
    float depthWeight = exp(-depthDelta * (3.0 / maxAllowedDepthStep));

    float ndot = dot(centerNormal, sampleNormal);
    float normalMinDot = u_SSSParams.z;
    if (ndot < normalMinDot) {
        return 0.0;
    }
    float normalWeight = pow(saturate((ndot - normalMinDot) / max(1.0 - normalMinDot, 1e-4)), 2.0);
    return depthWeight * normalWeight;
}

float3 EvaluateBurleySubsurfaceProfile(float2 uv, float4 centerControl, float4 centerSample, out float3 outSubsurfaceColor) {
    outSubsurfaceColor = float3(1.0, 1.0, 1.0);
    float3 centerDiffuse = centerSample.rgb;
    float sssOpacity = saturate(centerControl.r);
    if (sssOpacity <= 0.001) {
        return centerDiffuse;
    }

    uint centerProfileIdx = KiteDecodeSubsurfaceProfileIndexFromControl(centerControl);
    KiteSubsurfaceProfileData profile = KiteLoadSubsurfaceProfile(u_ProfileAtlasTex, centerProfileIdx);
    outSubsurfaceColor = profile.SubsurfaceColor;
    if (!profile.EnableBurley) {
        return centerDiffuse;
    }

    float centerRawDepth = u_DepthTex.SampleLevel(u_PointSampler, uv, 0.0);
    if (KiteIsSkyDepth(centerRawDepth)) {
        return centerDiffuse;
    }
    float centerDepth = LinearizeViewDepth(centerRawDepth);
    float3 centerNormal = SafeNormalizeNormal(u_NormalTex.SampleLevel(u_PointSampler, uv, 0.0).xyz);

    float projectionW = (u_Reserved[0].x > 0.5) ? max(centerDepth, 0.1) : 1.0;
    float axisTexel = dot(abs(u_DirectionAndProj.xy), u_ScreenSize.zw);
    float uvPerMeter = u_DirectionAndProj.z / projectionW;
    if (uvPerMeter <= 1e-6) {
        return centerDiffuse;
    }

    float3 dRGB = max(profile.MeanFreePathColor * profile.MeanFreePathMeters, float3(1e-4, 1e-4, 1e-4));
    float dMax = max(dRGB.r, max(dRGB.g, dRGB.b));
    float maxUvRadius = max(u_SSSParams.x, 0.40) * min(u_ScreenSize.x, u_ScreenSize.y) * axisTexel;
    float maxSupportMeters = min(8.0 * dMax, maxUvRadius / uvPerMeter);
    if (maxSupportMeters * uvPerMeter <= axisTexel * 0.25) {
        return centerDiffuse;
    }

    // 9-tap quadratic-spaced Christensen-Burley separable diffusion (normalized 1D CDF intervals)
    static const int kHalfTaps = 4;
    float prevMid = 0.5 * (1.0 / (float(kHalfTaps) * float(kHalfTaps))) * maxSupportMeters;
    float3 invD = 1.0 / max(dRGB, float3(1e-5, 1e-5, 1e-5));
    float3 invD3 = invD * (1.0 / 3.0);
    float3 prevE1 = exp(-prevMid * invD);
    float3 prevE2 = exp(-prevMid * invD3);
    float3 centerW = 2.0 * (0.125 * (1.0 - prevE1) + 0.375 * (1.0 - prevE2));

    float maxAllowedDepthStep = max(dMax * 2.5, 0.05);
    float invMaxDepthStep = 3.0 / maxAllowedDepthStep;
    float normalMinDot = u_SSSParams.z;
    float invNormalSpan = 1.0 / max(1.0 - normalMinDot, 1e-4);

    float3 accumColor = centerDiffuse * centerW;
    float3 accumWeight = centerW;
    float3 missedWeight = float3(0.0, 0.0, 0.0);

    [unroll]
    for (int k = 1; k <= kHalfTaps; ++k) {
        float tCurr = float(k) / float(kHalfTaps);
        float rCurr = (tCurr * tCurr) * maxSupportMeters;
        float rNext = (k < kHalfTaps)
            ? ((float(k + 1) / float(kHalfTaps)) * (float(k + 1) / float(kHalfTaps))) * maxSupportMeters
            : maxSupportMeters;
        float midNext = (k < kHalfTaps) ? (0.5 * (rCurr + rNext)) : maxSupportMeters;
        float3 nextE1 = exp(-midNext * invD);
        float3 nextE2 = exp(-midNext * invD3);
        float3 intervalW = 0.125 * (prevE1 - nextE1) + 0.375 * (prevE2 - nextE2);
        prevE1 = nextE1;
        prevE2 = nextE2;

        float2 offsetUV = u_DirectionAndProj.xy * (rCurr * uvPerMeter);

        [unroll]
        for (int s = -1; s <= 1; s += 2) {
            float2 sampleUV = uv + offsetUV * float(s);
            if (any(sampleUV < u_ScreenSize.zw * 0.5) || any(sampleUV > 1.0 - u_ScreenSize.zw * 0.5)) {
                missedWeight += intervalW;
                continue;
            }
            float4 sampleControl = u_ControlTex.SampleLevel(u_PointSampler, sampleUV, 0.0);
            if (!KiteIsSubsurfaceProfileControl(sampleControl) ||
                KiteDecodeSubsurfaceProfileIndexFromControl(sampleControl) != centerProfileIdx) {
                missedWeight += intervalW;
                continue;
            }
            float sampleRawDepth = u_DepthTex.SampleLevel(u_PointSampler, sampleUV, 0.0);
            if (KiteIsSkyDepth(sampleRawDepth)) {
                missedWeight += intervalW;
                continue;
            }
            float depthDelta = abs(centerDepth - LinearizeViewDepth(sampleRawDepth));
            if (depthDelta > maxAllowedDepthStep) {
                missedWeight += intervalW;
                continue;
            }
            float3 sampleNormal = SafeNormalizeNormal(u_NormalTex.SampleLevel(u_PointSampler, sampleUV, 0.0).xyz);
            float ndot = dot(centerNormal, sampleNormal);
            if (ndot < normalMinDot) {
                missedWeight += intervalW;
                continue;
            }
            float4 sampleDiffuse = u_InputDiffuse.SampleLevel(u_PointSampler, sampleUV, 0.0);
            if (sampleDiffuse.a != centerSample.a) {
                missedWeight += intervalW;
                continue;
            }
            float nw = saturate((ndot - normalMinDot) * invNormalSpan);
            float bilateral = exp(-depthDelta * invMaxDepthStep) * (nw * nw);

            accumColor += sampleDiffuse.rgb * (intervalW * bilateral);
            accumWeight += intervalW * bilateral;
            missedWeight += intervalW * (1.0 - bilateral);
        }
    }

    // Conservation across silhouette/profile boundaries: assign rejected mass back to center surface.
    accumColor += centerDiffuse * missedWeight;
    accumWeight += missedWeight;

    float3 diffused = accumColor / max(accumWeight, float3(1e-4, 1e-4, 1e-4));
    return lerp(centerDiffuse, diffused, sssOpacity);
}

float3 ToneMapACESSSS(float3 x) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return saturate((x * (a * x + b)) / (x * (c * x + d) + e));
}

float4 PSBlurH(VSOutput input) : SV_Target0 {
    float4 centerControl = u_ControlTex.SampleLevel(u_PointSampler, input.TexCoord, 0.0);
    if (abs(centerControl.a) <= 0.001) {
        return float4(0.0, 0.0, 0.0, 0.0);
    }
    float4 centerSample = u_InputDiffuse.SampleLevel(u_PointSampler, input.TexCoord, 0.0);
    float centerKeyHi = u_CrispTex.SampleLevel(u_PointSampler, input.TexCoord, 0.0).a;
    float3 unusedSubsurfaceColor = float3(1.0, 1.0, 1.0);
    float3 blurred = float3(0.0, 0.0, 0.0);
    [branch]
    if (KiteIsSubsurfaceProfileControl(centerControl)) {
        blurred = EvaluateBurleySubsurfaceProfile(input.TexCoord, centerControl, centerSample, unusedSubsurfaceColor);
    } else {
        blurred = EvaluateSeparableSSS(input.TexCoord, centerControl, centerSample, centerKeyHi);
    }
    return float4(clamp(blurred, 0.0, 65000.0), centerSample.a);
}

float4 PSBlurVComposite(VSOutput input) : SV_Target0 {
    float4 sceneColor = u_SceneColorTex.SampleLevel(u_PointSampler, input.TexCoord, 0.0);
    float4 centerControl = u_ControlTex.SampleLevel(u_PointSampler, input.TexCoord, 0.0);
    if (abs(centerControl.a) <= 0.001) {
        // Non-SSS opaque geometry & background sky remain completely untouched.
        return sceneColor;
    }

    float4 centerSample = u_InputDiffuse.SampleLevel(u_PointSampler, input.TexCoord, 0.0);
    float4 crisp = u_CrispTex.SampleLevel(u_PointSampler, input.TexCoord, 0.0);
    const bool isProfile = KiteIsSubsurfaceProfileControl(centerControl);
    float3 subsurfaceColor = float3(1.0, 1.0, 1.0);
    float3 diffusedSSS = float3(0.0, 0.0, 0.0);
    [branch]
    if (isProfile) {
        diffusedSSS = EvaluateBurleySubsurfaceProfile(input.TexCoord, centerControl, centerSample, subsurfaceColor);
        diffusedSSS *= lerp(float3(1.0, 1.0, 1.0), subsurfaceColor, saturate(centerControl.r));
    } else {
        diffusedSSS = EvaluateSeparableSSS(input.TexCoord, centerControl, centerSample, crisp.a);
    }
    float3 combined = clamp(crisp.rgb + diffusedSSS, 0.0, 65000.0);
    if (u_SSSParams.w <= 0.0) {
        combined = pow(max(ToneMapACESSSS(combined), 0.0), 1.0 / 2.2);
    }
    return float4(combined, sceneColor.a);
}
