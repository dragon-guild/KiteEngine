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

#ifndef KITE_HAIR_SHADING_COMMON_HLSLI
#define KITE_HAIR_SHADING_COMMON_HLSLI

// Shared Marschner R, TT, TRT + Zinke/Karis dual-scattering hair shading model (M53 S14).
// Pure math header (zero resource bindings): consumed by ForwardPBR, MaterialSurface,
// VisDeferredLighting, and unit parity compute kernels.

#define KITE_HAIR_PI 3.14159265359
#define KITE_HAIR_CUTICLE_ALPHA (2.0 * KITE_HAIR_PI / 180.0)

struct KiteHairLobeEval {
    float3 R;
    float3 TT;
    float3 TRT;
    float3 DualScatter;
};

float KiteHairGaussianM(float beta, float theta) {
    float b = max(beta, 1e-3);
    float invVar = rcp(b * b);
    return exp(-0.5 * theta * theta * invVar) / (sqrt(2.0 * KITE_HAIR_PI) * b);
}

KiteHairLobeEval KiteEvaluateHairLobes(
    float3 baseColor,
    float specular,
    float roughness,
    float scatter,
    float backlit,
    float3 hairT,
    float3 V,
    float3 L,
    float shadowTerm) {
    KiteHairLobeEval outEval;
    float3 safeBase = max(baseColor, float3(1e-3, 1e-3, 1e-3));
    float3 T = normalize(hairT);

    float sinThetaL = clamp(dot(T, L), -0.9999, 0.9999);
    float sinThetaV = clamp(dot(T, V), -0.9999, 0.9999);
    float thetaL = asin(sinThetaL);
    float thetaV = asin(sinThetaV);
    float thetaH = 0.5 * (thetaL + thetaV);
    float thetaD = 0.5 * (thetaL - thetaV);
    float cosThetaD = max(cos(thetaD), 0.15);
    float invCosThetaD2 = rcp(max(cosThetaD * cosThetaD, 0.12));

    float3 Lperp = L - T * sinThetaL;
    float3 Vperp = V - T * sinThetaV;
    float lenL = length(Lperp);
    float lenV = length(Vperp);
    float cosPhi = (lenL > 1e-4 && lenV > 1e-4)
        ? clamp(dot(Lperp, Vperp) / (lenL * lenV), -1.0, 1.0)
        : 0.0;

    float betaR = clamp(roughness * roughness, 0.04, 1.0);
    float betaTT = 0.5 * betaR;
    float betaTRT = 2.0 * betaR;

    float shiftR = -2.0 * KITE_HAIR_CUTICLE_ALPHA;
    float shiftTT = KITE_HAIR_CUTICLE_ALPHA;
    float shiftTRT = 4.0 * KITE_HAIR_CUTICLE_ALPHA;

    float M_R = KiteHairGaussianM(betaR, thetaH - shiftR);
    float M_TT = KiteHairGaussianM(betaTT, thetaH - shiftTT);
    float M_TRT = KiteHairGaussianM(betaTRT, thetaH - shiftTRT);

    // Azimuthal functions (Karis / UE4 analytic Marschner fit)
    float N_R = 0.25 * sqrt(saturate(0.5 * (1.0 + cosPhi)));
    float N_TT = 0.38 * exp(-3.65 * cosPhi - 3.98);
    float N_TRT = 0.50 * exp(17.0 * cosPhi - 16.78) + 0.08 / KITE_HAIR_PI;

    // Fresnel & strand volume attenuation (IOR=1.55 baseline at Specular=0.5)
    float f0 = clamp(0.0465 * (clamp(specular, 0.0, 1.0) / 0.5), 0.0, 0.16);
    float cosGamma = cosThetaD * sqrt(saturate(0.5 + 0.5 * cosPhi));
    float F_R = f0 + (1.0 - f0) * pow(saturate(1.0 - cosGamma), 5.0);
    float F_D = f0 + (1.0 - f0) * pow(saturate(1.0 - cosThetaD), 5.0);

    float backlitGain = lerp(0.15, 1.85, saturate(backlit));
    float3 A_R = float3(F_R, F_R, F_R);
    float3 A_TT = (1.0 - F_D) * (1.0 - F_D) * pow(safeBase, 0.8 / max(cosThetaD, 0.25)) * backlitGain;
    float3 A_TRT = (1.0 - F_D) * (1.0 - F_D) * F_D * pow(safeBase, 1.6 / max(cosThetaD, 0.25));

    float vis = saturate(shadowTerm);
    outEval.R = (M_R * N_R * invCosThetaD2) * A_R * vis;
    outEval.TT = (M_TT * N_TT * invCosThetaD2) * A_TT * vis;
    outEval.TRT = (M_TRT * N_TRT * invCosThetaD2) * A_TRT * vis;

    // Zinke / Karis dual-scattering multi-bounce approximation
    float wrapAzimuth = saturate((0.5 + 0.5 * (-cosPhi)) * 0.65 + 0.35);
    float dualShadow = lerp(vis, 1.0, 0.65);
    outEval.DualScatter = safeBase * saturate(scatter) * (0.35 / KITE_HAIR_PI) * wrapAzimuth * dualShadow;
    return outEval;
}

void KiteEvaluateHairDirect(
    float3 baseColor,
    float specular,
    float roughness,
    float scatter,
    float backlit,
    float3 hairT,
    float3 N,
    float3 V,
    float3 L,
    float shadowTerm,
    float specToggle,
    out float3 outDiff,
    out float3 outSpec) {
    KiteHairLobeEval lobes = KiteEvaluateHairLobes(baseColor, specular, roughness, scatter, backlit, hairT, V, L, shadowTerm);
    float3 safeBase = max(baseColor, float3(0.0, 0.0, 0.0));
    float3 T = normalize(hairT);
    // Kajiya-style cylinder diffuse fake normal for wrapped indirect-like direct fill
    float3 fakeN = normalize(N - T * dot(N, T) * 0.6 + V * 0.2);
    float cylinderNdotL = saturate(dot(fakeN, L) * 0.75 + 0.25);
    outDiff = safeBase * (cylinderNdotL / KITE_HAIR_PI) * saturate(shadowTerm) + lobes.DualScatter;
    outSpec = (lobes.R + lobes.TT + lobes.TRT) * specToggle;
}

#endif // KITE_HAIR_SHADING_COMMON_HLSLI
