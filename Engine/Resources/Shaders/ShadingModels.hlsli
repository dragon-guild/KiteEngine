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

#ifndef KITE_SHADING_MODELS_INCLUDED
#define KITE_SHADING_MODELS_INCLUDED

#include "HairShadingCommon.hlsli"
#include "WaterOpticalCommon.hlsli"
#include "ThinTranslucentCommon.hlsli"

// =============================================================================
// KiteEngine - Shared Zero-Binding BRDF & Shading Model Library (M53 S10)
// Pure-math HLSL shared across ForwardPBR, MaterialSurface, VisDeferredLighting,
// and RayTracingCommon (Zero Texture/CBuffer/register declarations).
// =============================================================================

#ifndef KITE_SHADING_PI
#define KITE_SHADING_PI 3.14159265358979323846
#endif
#ifndef KITE_SHADING_INV_PI
#define KITE_SHADING_INV_PI 0.31830988618379067154
#endif

// Self-contained core isotropic GGX BRDF primitives
float KiteDistributionGGX(float3 N, float3 H, float roughness) {
    float a = roughness * roughness;
    float a2 = a * a;
    float NdotH = saturate(dot(N, H));
    float NdotH2 = NdotH * NdotH;
    float denom = (1.0 - NdotH2) + a2 * NdotH2;
    denom = KITE_SHADING_PI * denom * denom;
    return a2 / max(denom, 1e-12);
}

float KiteGeometrySchlickGGX(float NdotV, float roughness) {
    float r = (roughness + 1.0);
    float k = (r * r) / 8.0;
    return NdotV / (NdotV * (1.0 - k) + k);
}

float KiteGeometrySmith(float3 N, float3 V, float3 L, float roughness) {
    float NdotV = max(dot(N, V), 0.0);
    float NdotL = max(dot(N, L), 0.0);
    float ggx2 = KiteGeometrySchlickGGX(NdotV, roughness);
    float ggx1 = KiteGeometrySchlickGGX(NdotL, roughness);
    return ggx1 * ggx2;
}

float3 KiteFresnelSchlick(float cosTheta, float3 F0) {
    return F0 + (1.0 - F0) * pow(saturate(1.0 - cosTheta), 5.0);
}

float3 KiteFresnelSchlickRoughness(float cosTheta, float3 F0, float roughness) {
    float3 maxRef = max(float3(1.0 - roughness, 1.0 - roughness, 1.0 - roughness), F0);
    return F0 + (maxRef - F0) * pow(saturate(1.0 - cosTheta), 5.0);
}

// Exact correlated Smith-GGX directional single-scatter albedo E_ss(NdotV, roughness)
// indexed over rows = roughness in [0..1] (step 1/8) and cols = sqrt(NdotV) in [0..1] (step 1/8).
static const float kKiteGGXEssTable[81] = {
    0.88894, 0.99762, 0.99988, 1.00000, 1.00000, 1.00000, 1.00000, 1.00000, 1.00000,
    0.97946, 0.88883, 0.96365, 0.99260, 0.99782, 0.99918, 0.99969, 0.99988, 0.99976,
    0.98894, 0.94613, 0.88776, 0.91916, 0.96265, 0.98323, 0.99035, 0.99415, 0.99580,
    0.99066, 0.96897, 0.91506, 0.87883, 0.88667, 0.92085, 0.94947, 0.96606, 0.97571,
    0.99104, 0.97424, 0.92550, 0.86562, 0.83919, 0.84356, 0.86670, 0.89355, 0.91593,
    0.99088, 0.97151, 0.91186, 0.84820, 0.79954, 0.76995, 0.76347, 0.77454, 0.79572,
    0.99040, 0.96394, 0.88538, 0.81280, 0.74465, 0.69009, 0.65233, 0.63208, 0.62701,
    0.98969, 0.95281, 0.85575, 0.76311, 0.67489, 0.59918, 0.53711, 0.48861, 0.45219,
    0.98879, 0.93885, 0.82166, 0.70577, 0.59743, 0.50402, 0.42537, 0.36032, 0.30697
};

float KiteApproxGGXSingleScatterEnergy(float NdotV, float roughness) {
    float u = sqrt(saturate(NdotV)) * 8.0;
    float v = saturate(roughness) * 8.0;
    uint i0 = min(uint(floor(u)), 7u);
    uint j0 = min(uint(floor(v)), 7u);
    float fx = saturate(u - float(i0));
    float fy = saturate(v - float(j0));
    uint idx00 = j0 * 9u + i0;
    float a = lerp(kKiteGGXEssTable[idx00], kKiteGGXEssTable[idx00 + 1u], fx);
    float b = lerp(kKiteGGXEssTable[idx00 + 9u], kKiteGGXEssTable[idx00 + 10u], fx);
    return clamp(lerp(a, b, fy), 0.05, 1.0);
}

float3 KiteComputeGGXEnergyCompensation(float3 F0, float singleScatterEnergy, bool enableCompensation) {
    if (!enableCompensation) {
        return float3(1.0, 1.0, 1.0);
    }
    float safeE = clamp(singleScatterEnergy, 0.05, 1.0);
    return min(1.0 + F0 * (1.0 / safeE - 1.0), 8.0);
}

float KiteComputeClearcoatEnergyCompensation(float coatSingleScatterEnergy, bool enableCompensation) {
    return KiteComputeGGXEnergyCompensation(float3(0.04, 0.04, 0.04), coatSingleScatterEnergy, enableCompensation).x;
}

// Evaluates thin-leaf back-lit diffuse + forward-scatter transmission for TwoSidedFoliage surfaces.
float3 KiteEvaluateTwoSidedFoliageTransmission(float3 N, float3 V, float3 L, float3 foliageTint) {
    float backNdotL = saturate(dot(-N, L));
    float wrapScatter = saturate((-dot(N, L) + 0.5) / 1.5);
    float viewBackScatter = pow(saturate(dot(V, -L)), 4.0) * 0.65 + 0.35;
    return foliageTint * (backNdotL * 0.65 + wrapScatter * 0.35) * viewBackScatter * KITE_SHADING_INV_PI;
}

float2 AnisotropicAxes(float roughness, float anisotropy) {
    float aspect = sqrt(1.0 - 0.9 * abs(clamp(anisotropy, -1.0, 1.0)));
    float a = max(roughness * roughness, 0.001);
    return anisotropy >= 0 ? float2(a / aspect, a * aspect) : float2(a * aspect, a / aspect);
}

// Isotropic height-correlated Smith-GGX (matches MaterialGeometry at anisotropy == 0 with zero T/B registers).
float GeometrySmithCorrelatedGGX(float NdotV, float NdotL, float roughness) {
    float a = max(roughness * roughness, 0.001);
    float a2 = a * a;
    float nv = max(abs(NdotV), 0.001);
    float nl = max(abs(NdotL), 0.001);
    float nv2 = nv * nv;
    float nl2 = nl * nl;
    float lambdaV = 0.5 * (sqrt(1.0 + a2 * max(1.0 - nv2, 0.0) / nv2) - 1.0);
    float lambdaL = 0.5 * (sqrt(1.0 + a2 * max(1.0 - nl2, 0.0) / nl2) - 1.0);
    return 1.0 / (1.0 + lambdaV + lambdaL);
}

float MaterialDistribution(float3 N, float3 H, float3 T, float3 B, float roughness, float anisotropy) {
    float2 axes = AnisotropicAxes(roughness, anisotropy);
    float3 v = float3(dot(T, H) / axes.x, dot(B, H) / axes.y, dot(N, H));
    float d = dot(v, v);
    return 1.0 / max(KITE_SHADING_PI * axes.x * axes.y * d * d, 1e-8);
}

float AnisotropicLambda(float3 N, float3 W, float3 T, float3 B, float2 axes) {
    float nw = max(abs(dot(N, W)), 0.001);
    float2 projected = float2(dot(T, W), dot(B, W)) * axes;
    return 0.5 * (sqrt(1.0 + dot(projected, projected) / (nw * nw)) - 1.0);
}

float MaterialGeometry(float3 N, float3 V, float3 L, float3 T, float3 B, float roughness, float anisotropy) {
    float2 axes = AnisotropicAxes(roughness, anisotropy);
    return 1.0 / (1.0 + AnisotropicLambda(N, V, T, B, axes) + AnisotropicLambda(N, L, T, B, axes));
}

void ApplyClearcoatSplit(
    inout float3 diffLighting,
    inout float3 specLighting,
    float3 N,
    float3 V,
    float3 L,
    float nl,
    float coatStrength,
    float coatRoughness,
    float specularToggle,
    float coatEnergyComp = 1.0,
    float coatDirectionalAlbedo = -1.0) {
    float coat = saturate(coatStrength) * specularToggle;
    if (coat <= 0.0) return;
    float r = clamp(coatRoughness, 0.04, 1.0);
    float3 hSum = V + L;
    float hLenSq = dot(hSum, hSum);
    float3 H = (hLenSq > 1e-6) ? (hSum * rsqrt(hLenSq)) : N;
    float f = 0.04 + 0.96 * pow(1.0 - saturate(dot(V, H)), 5.0);
    float nv = max(dot(N, V), 0.001);
    float coatBRDF = KiteDistributionGGX(N, H, r) * GeometrySmithCorrelatedGGX(nv, max(nl, 0.001), r) * f /
                     max(4.0 * nv * max(nl, 0.001), 0.0001);
    coatBRDF *= coatEnergyComp;
    float atten = (coatDirectionalAlbedo >= 0.0)
        ? (1.0 - saturate(coat * coatDirectionalAlbedo))
        : ((1.0 - coat * f) * (1.0 - coat * f));
    diffLighting *= atten;
    specLighting = specLighting * atten + coat * coatBRDF * nl;
}

void KiteEvaluateStandardDirectBRDF(
    float3 N,
    float3 V,
    float3 L,
    float3 diffuseColor,
    float3 F0,
    float roughness,
    float3 energyComp,
    out float3 outDiff,
    out float3 outSpec) {
    float NdotL = saturate(dot(N, L));
    float NdotV = max(dot(N, V), 0.001);
    outDiff = diffuseColor * KITE_SHADING_INV_PI * NdotL;
    outSpec = float3(0.0, 0.0, 0.0);
    float3 Hsum = V + L;
    float hLenSq = dot(Hsum, Hsum);
    if (NdotL > 0.0 && hLenSq > 1e-6) {
        float3 H = Hsum * rsqrt(hLenSq);
        float safeR = clamp(roughness, 0.04, 1.0);
        float D = KiteDistributionGGX(N, H, safeR);
        float G = GeometrySmithCorrelatedGGX(NdotV, NdotL, safeR);
        float3 F = KiteFresnelSchlick(saturate(dot(V, H)), F0);
        outSpec = (D * G * F / max(4.0 * NdotV * NdotL, 0.001)) * energyComp * NdotL;
    }
}

float3 KiteEvaluateRTHitDirectSpecular(
    float3 N,
    float3 V,
    float3 L,
    float3 F0,
    float roughness,
    bool enableEnergyCompensation = true) {
    float NdotL = saturate(dot(N, L));
    float NdotV = max(dot(N, V), 0.001);
    float3 H = V + L;
    float hLenSq = dot(H, H);
    if (NdotL <= 0.0 || hLenSq <= 1e-6) {
        return float3(0.0, 0.0, 0.0);
    }
    H = H * rsqrt(hLenSq);
    float safeR = clamp(roughness, 0.04, 1.0);
    float D = KiteDistributionGGX(N, H, safeR);
    float G = GeometrySmithCorrelatedGGX(NdotV, NdotL, safeR);
    float VdotH = saturate(dot(V, H));
    float3 F = KiteFresnelSchlick(VdotH, F0);
    float3 energyComp = KiteComputeGGXEnergyCompensation(
        F0, KiteApproxGGXSingleScatterEnergy(NdotV, safeR), enableEnergyCompensation);
    return min((D * G * F / max(4.0 * NdotV * NdotL, 0.001)) * energyComp, float3(16.0, 16.0, 16.0)) * NdotL;
}

// =============================================================================
// Character Shading Model GBuffer3 Payload Contracts (M53 S10 -> S12/S13/S14)
// =============================================================================
struct KiteSubsurfaceProfilePayload {
    uint  ProfileIndex;
    float Opacity;
    float DualSpecBlend;
    float Curvature;
};

KiteSubsurfaceProfilePayload KiteUnpackSubsurfaceProfileGBuffer3(float4 gb3) {
    KiteSubsurfaceProfilePayload p;
    p.ProfileIndex = uint(clamp(round(gb3.x), 0.0, 63.0));
    p.Opacity = saturate(gb3.y);
    p.DualSpecBlend = saturate(gb3.z);
    p.Curvature = saturate(gb3.w);
    return p;
}

struct KiteEyePayload {
    float2 IrisNormalOct;
    float  IrisMask;
    float  IrisDistance;
};

KiteEyePayload KiteUnpackEyeGBuffer3(float4 gb3) {
    KiteEyePayload p;
    p.IrisNormalOct = clamp(gb3.xy, -1.0, 1.0);
    p.IrisMask = saturate(gb3.z);
    p.IrisDistance = max(gb3.w, 0.0);
    return p;
}

// Concave cornea caustic approximation for Eye shading model (M53 S13).
float KiteEvaluateEyeCausticFactor(float3 corneaN, float3 irisN, float3 L, float irisMask, float irisDistance) {
    float corneaNdotL = saturate(dot(corneaN, L));
    float irisNdotL = saturate(dot(irisN, L));
    float focus = irisNdotL * irisNdotL * corneaNdotL;
    return 1.0 + saturate(irisMask) * saturate(irisDistance * 2.0) * 0.30 * focus;
}

struct KiteHairPayload {
    float TangentAngle;
    float Scatter;
    float Backlit;
    float Specular;
};

KiteHairPayload KiteUnpackHairGBuffer3(float4 gb3) {
    KiteHairPayload p;
    p.TangentAngle = gb3.x;
    p.Scatter = saturate(gb3.y);
    p.Backlit = saturate(gb3.z);
    p.Specular = saturate(gb3.w);
    return p;
}

#endif // KITE_SHADING_MODELS_INCLUDED
