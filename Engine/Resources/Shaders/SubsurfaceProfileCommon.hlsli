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

#ifndef KITE_SUBSURFACE_PROFILE_COMMON_INCLUDED
#define KITE_SUBSURFACE_PROFILE_COMMON_INCLUDED

#ifndef KITE_SSP_PI
#define KITE_SSP_PI 3.14159265359
#endif

// =============================================================================
// SubsurfaceProfile Atlas & Burley / Dual-Lobe / Transmission Helpers (M53 S12)
// Atlas layout: 64x4 RGBA16_FLOAT texture (x = profileIndex [0..63], y = row [0..3])
//   Row 0: (MeanFreePathColor.rgb, MeanFreePathDistance * WorldUnitScale)
//   Row 1: (SubsurfaceColor.rgb,   DualSpecLobeMix)
//   Row 2: (TransmissionTint.rgb,  NormalScale)
//   Row 3: (DualSpecRoughness0, DualSpecRoughness1, ScatteringDistribution, EnableBurley)
// =============================================================================

struct KiteSubsurfaceProfileData {
    float3 MeanFreePathColor;
    float  MeanFreePathMeters;
    float3 SubsurfaceColor;
    float  DualSpecLobeMix;
    float3 TransmissionTintColor;
    float  NormalScale;
    float  DualSpecRoughness0;
    float  DualSpecRoughness1;
    float  ScatteringDistribution;
    bool   EnableBurley;
};

KiteSubsurfaceProfileData KiteGetDefaultSubsurfaceProfile() {
    KiteSubsurfaceProfileData p;
    p.MeanFreePathColor = float3(1.0, 0.35, 0.22);
    p.MeanFreePathMeters = 0.012;
    p.SubsurfaceColor = float3(0.96, 0.78, 0.68);
    p.DualSpecLobeMix = 0.15;
    p.TransmissionTintColor = float3(1.0, 0.26, 0.14);
    p.NormalScale = 0.08;
    p.DualSpecRoughness0 = 0.35;
    p.DualSpecRoughness1 = 0.72;
    p.ScatteringDistribution = 0.55;
    p.EnableBurley = true;
    return p;
}

KiteSubsurfaceProfileData KiteLoadSubsurfaceProfile(Texture2D<float4> atlasTex, uint profileIndex) {
    uint width = 0u;
    uint height = 0u;
    atlasTex.GetDimensions(width, height);
    if (width < 1u || height < 4u) {
        return KiteGetDefaultSubsurfaceProfile();
    }
    int idx = int(min(profileIndex, width - 1u));
    float4 r0 = atlasTex.Load(int3(idx, 0, 0));
    float4 r1 = atlasTex.Load(int3(idx, 1, 0));
    float4 r2 = atlasTex.Load(int3(idx, 2, 0));
    float4 r3 = atlasTex.Load(int3(idx, 3, 0));
    if (r0.w <= 1e-6) {
        return KiteGetDefaultSubsurfaceProfile();
    }
    KiteSubsurfaceProfileData p;
    p.MeanFreePathColor = clamp(r0.rgb, float3(1e-4, 1e-4, 1e-4), float3(1.0, 1.0, 1.0));
    p.MeanFreePathMeters = clamp(r0.w, 1e-4, 200.0);
    p.SubsurfaceColor = saturate(r1.rgb);
    p.DualSpecLobeMix = saturate(r1.w);
    p.TransmissionTintColor = saturate(r2.rgb);
    p.NormalScale = saturate(r2.w);
    p.DualSpecRoughness0 = clamp(r3.x, 0.04, 1.0);
    p.DualSpecRoughness1 = clamp(r3.y, 0.04, 1.0);
    p.ScatteringDistribution = clamp(r3.z, -0.95, 0.95);
    p.EnableBurley = (r3.w > 0.5);
    return p;
}

void KiteResolveSkinDualSpecLobes(
    float materialRoughness,
    KiteSubsurfaceProfileData profile,
    float dualSpecBlendOverride,
    out float outR0,
    out float outR1,
    out float outMix) {
    // At materialRoughness == 0.5 (default neutral mid-roughness), rScale == 1.0
    // so DualSpecRoughness0 and DualSpecRoughness1 evaluate at their authored values.
    float rScale = clamp(materialRoughness * 2.0, 0.25, 2.5);
    outR0 = clamp(profile.DualSpecRoughness0 * rScale, 0.04, 1.0);
    outR1 = clamp(profile.DualSpecRoughness1 * rScale, 0.04, 1.0);
    outMix = saturate((dualSpecBlendOverride >= 0.0) ? dualSpecBlendOverride : profile.DualSpecLobeMix);
}

#ifdef KITE_SHADING_MODELS_INCLUDED
float3 KiteEvaluateSkinDualLobeDirectSpec(
    float3 N,
    float3 V,
    float3 L,
    float3 F0,
    float r0,
    float r1,
    float lobeMix,
    float3 comp0,
    float3 comp1,
    float specularToggle) {
    float NdotL = max(dot(N, L), 0.0);
    if (NdotL <= 0.0) return float3(0.0, 0.0, 0.0);
    float3 Hsum = V + L;
    float hLenSq = dot(Hsum, Hsum);
    if (hLenSq <= 1e-6) return float3(0.0, 0.0, 0.0);
    float3 H = Hsum * rsqrt(hLenSq);
    float NdotV = max(dot(N, V), 0.001);
    float denom = max(4.0 * NdotV * max(NdotL, 0.001), 0.0001);
    float3 F = KiteFresnelSchlick(saturate(dot(H, V)), F0);

    float D0 = KiteDistributionGGX(N, H, r0);
    float G0 = GeometrySmithCorrelatedGGX(NdotV, NdotL, r0);
    float3 spec0 = (D0 * G0 * F / denom) * comp0;

    float D1 = KiteDistributionGGX(N, H, r1);
    float G1 = GeometrySmithCorrelatedGGX(NdotV, NdotL, r1);
    float3 spec1 = (D1 * G1 * F / denom) * comp1;

    return lerp(spec0, spec1, lobeMix) * specularToggle * NdotL;
}
#endif

float3 KiteComputeSubsurfaceProfileTransBase(
    float3 albedo,
    float metallic,
    float sssOpacity,
    float thicknessMeters,
    KiteSubsurfaceProfileData profile) {
    float effThickness = (thicknessMeters > 1e-4) ? thicknessMeters : 0.08;
    float3 mfpRGB = max(profile.MeanFreePathColor * profile.MeanFreePathMeters, float3(1e-4, 1e-4, 1e-4));
    float3 transmittance = exp(-effThickness / mfpRGB) * saturate(profile.TransmissionTintColor);
    return transmittance * albedo * saturate(sssOpacity) * (1.0 - metallic);
}

float3 KiteEvaluateSubsurfaceProfileTransmissionFast(
    float3 N,
    float3 V,
    float3 L,
    float3 transBase,
    float normalScale,
    float scatterG) {
    float3 backDir = normalize(L + N * normalScale);
    float VdotBack = saturate(dot(V, -backDir));
    float g = clamp(scatterG, -0.9, 0.9);
    float hgDenom = max(1.0 + g * g - 2.0 * g * VdotBack, 0.05);
    float hg = (1.0 - g * g) / max(4.0 * KITE_SSP_PI * pow(hgDenom, 1.5), 1e-3);
    float backWrap = saturate(dot(-N, L) * 0.5 + 0.5);
    float phase = hg * 0.35 + backWrap * 0.15;
    return transBase * phase;
}

float3 KiteEvaluateSubsurfaceProfileTransmission(
    float3 N,
    float3 V,
    float3 L,
    float3 albedo,
    float metallic,
    float sssOpacity,
    float thicknessMeters,
    KiteSubsurfaceProfileData profile) {
    float3 transBase = KiteComputeSubsurfaceProfileTransBase(albedo, metallic, sssOpacity, thicknessMeters, profile);
    return KiteEvaluateSubsurfaceProfileTransmissionFast(
        N, V, L, transBase, profile.NormalScale, profile.ScatteringDistribution);
}

// Exact integral over [a, b] (meters) of the normalized 1D Christensen-Burley PDF:
// p(r) = (exp(-|r|/d) + exp(-|r|/(3d))) / (8d).
float3 KiteBurley1DCdfInterval(float a, float b, float3 d) {
    float3 invD = 1.0 / max(d, float3(1e-5, 1e-5, 1e-5));
    float3 term1 = exp(-a * invD) - exp(-b * invD);
    float3 term2 = exp(-a * invD * (1.0 / 3.0)) - exp(-b * invD * (1.0 / 3.0));
    return 0.125 * term1 + 0.375 * term2;
}

// SubsurfaceControl target encoding:
// - Legacy Subsurface: a > 0 (clamped world radius), rgb = sssTint
// - SubsurfaceProfile: a < -0.5 encoded as -(profileIndex + 1.0), r = opacity, g = profileIndex, b = dualSpecMix
float4 KitePackSubsurfaceProfileControl(uint profileIndex, float opacity, float dualSpecBlend) {
    float idxF = float(min(profileIndex, 63u));
    return float4(saturate(opacity), idxF, saturate(dualSpecBlend), -(idxF + 1.0));
}

bool KiteIsSubsurfaceProfileControl(float4 ctrl) {
    return ctrl.a < -0.5;
}

uint KiteDecodeSubsurfaceProfileIndexFromControl(float4 ctrl) {
    return uint(clamp(round(-ctrl.a - 1.0), 0.0, 63.0));
}

#endif // KITE_SUBSURFACE_PROFILE_COMMON_INCLUDED
