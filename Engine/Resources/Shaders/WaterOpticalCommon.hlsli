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

#ifndef KITE_WATER_OPTICAL_COMMON_HLSLI
#define KITE_WATER_OPTICAL_COMMON_HLSLI

// =============================================================================
// KiteEngine - Shared Zero-Binding Water Optical & Volume Math (M53 S15)
// Pure-math HLSL shared across Engine/Resources/Shaders/WaterCommon.hlsli and
// MaterialSurface / ShadingModels (SingleLayerWater), with zero Texture/CBV
// register declarations and zero dependency on the standalone Water plugin.
// =============================================================================

#ifndef KITE_WATER_PI
#define KITE_WATER_PI 3.14159265358979323846
#endif
#ifndef KITE_WATER_INV_PI
#define KITE_WATER_INV_PI 0.31830988618379067154
#endif

// Exact Schlick Fresnel with dielectric IOR clamped to legacy water bounds (used by WaterSurface.hlsl).
float KiteWaterFresnelSchlick(float cosTheta, float ior) {
    float r0 = (1.0 - ior) / max(1.0 + ior, 1e-4);
    float f0 = clamp(r0 * r0, 0.02, 0.25);
    float x = saturate(1.0 - saturate(cosTheta));
    return f0 + (1.0 - f0) * (x * x * x * x * x);
}

// Exact Schlick Fresnel from general dielectric IOR (unclamped F0 so IOR -> 1.0 gives F0 -> 0.0).
float KiteWaterFresnelIOR(float cosTheta, float ior) {
    float safeIOR = max(ior, 1.0);
    float r0 = (safeIOR - 1.0) / max(safeIOR + 1.0, 1e-4);
    float f0 = r0 * r0;
    float x = saturate(1.0 - saturate(cosTheta));
    return f0 + (1.0 - f0) * (x * x * x * x * x);
}

// Exact spectral Beer-Lambert optical transmittance exp(-sigma * depth).
float3 KiteWaterBeerLambertTransmittance(float3 sigmaExtinction, float waterColumnMeters) {
    return exp(-max(sigmaExtinction, float3(0.0, 0.0, 0.0)) * max(waterColumnMeters, 0.0));
}

// Normalized Henyey-Greenstein phase function (integrates to 1 over sphere).
// cosTheta = dot(viewDir_to_eye, -sunDir_to_sun) so cosTheta == +1 for forward scattering.
float KiteWaterHenyeyGreensteinPhase(float cosTheta, float asymmetryG) {
    float g = clamp(asymmetryG, -0.95, 0.95);
    float g2 = g * g;
    float denom = max(1.0 + g2 - 2.0 * g * clamp(cosTheta, -1.0, 1.0), 1e-4);
    return (1.0 - g2) / (4.0 * KITE_WATER_PI * pow(denom, 1.5));
}

// Grazing-stable bounded screen-space refraction UV offset for SingleLayerWater.
// Tapers smoothly at shallow shoreline depths and at extreme grazing angles to avoid
// UV blowup, NaN/Inf, or out-of-bounds black edge artifacts.
float2 KiteWaterComputeGrazingStableRefractUV(
    float3 N,
    float3 V,
    float ior,
    float refractStrength,
    float waterDepthMeters,
    float2 screenUV,
    float2 invScreenSize) {
    float2 halfPixel = max(invScreenSize * 0.5, float2(1e-5, 1e-5));
    float NdotV = saturate(dot(N, V));
    float grazingStability = smoothstep(0.05, 0.35, NdotV);
    float depthFade = saturate(max(waterDepthMeters, 0.0) * 1.5);
    float iorScale = saturate(abs(max(ior, 1.0) - 1.0) * 2.5);
    float3 perturb = N - V * dot(N, V);
    float2 offset = perturb.xz * (saturate(refractStrength) * 0.04 * iorScale * grazingStability * depthFade);
    float offsetLen = length(offset);
    if (offsetLen > 0.06) {
        offset *= (0.06 / offsetLen);
    }
    return clamp(screenUV + offset, halfPixel, float2(1.0, 1.0) - halfPixel);
}

// Spectral Beer-Lambert absorption combined with suspended sediment scattering & wave crest SSS
// (shared by Engine/Resources/Shaders/WaterSurface.hlsl).
float3 KiteWaterEvaluateVolumeLighting(
    float3 refractedBg,
    float3 skyIrradiance,
    float3 sunColor,
    float3 sunDir,
    float3 viewDir,
    float3 waveNormal,
    float waterColumnMeters,
    float crestFactor,
    float3 absorptionRGB,
    float3 scatterRGB,
    float turbidity,
    float sssStrength) {
    float opticalDist = max(waterColumnMeters, 0.0);
    float3 sigma = max(absorptionRGB, float3(0.01, 0.01, 0.01)) * (1.0 + turbidity * 2.2);
    float3 transmittance = KiteWaterBeerLambertTransmittance(sigma, opticalDist);

    float3 volumeAlbedo = scatterRGB * (1.0 + turbidity * 1.6);
    float sunWrap = saturate(dot(waveNormal, sunDir) * 0.5 + 0.5);
    float3 inscatter = volumeAlbedo * (skyIrradiance * 0.35 + sunColor * sunWrap * 0.45);

    // Subsurface scattering through backlit thin wave crests toward viewer
    float backScatter = pow(saturate(dot(viewDir, -sunDir + waveNormal * 0.45)), 3.0);
    float3 sssRadiance = scatterRGB * sunColor * (backScatter * sssStrength * saturate(0.25 + crestFactor));

    return refractedBg * transmittance + inscatter * (1.0 - transmittance) + sssRadiance;
}

// Analytic single-layer water column integration with Beer-Lambert extinction (sigma_t = sigma_a + sigma_s),
// Henyey-Greenstein directional in-scattering, and Fresnel surface specular composition.
float3 KiteEvaluateSingleLayerWaterVolume(
    float3 refractedSceneColor,
    float waterDepthMeters,
    float3 absorptionSigma,
    float3 scatteringSigma,
    float phaseG,
    float3 sunColor,
    float3 sunDir,
    float3 viewDir,
    float3 ambientColor,
    float3 surfaceSpecularReflection,
    float fresnel) {
    float depth = max(waterDepthMeters, 0.0);
    float3 sigmaA = max(absorptionSigma, float3(0.0, 0.0, 0.0));
    float3 sigmaS = max(scatteringSigma, float3(0.0, 0.0, 0.0));
    float3 sigmaT = sigmaA + sigmaS;

    float3 transmittance = KiteWaterBeerLambertTransmittance(sigmaT, depth);
    float3 safeDenom = max(sigmaT, float3(1e-4, 1e-4, 1e-4));
    float3 columnIntegral = float3(
        (sigmaT.x > 1e-4) ? ((1.0 - transmittance.x) / safeDenom.x) : depth,
        (sigmaT.y > 1e-4) ? ((1.0 - transmittance.y) / safeDenom.y) : depth,
        (sigmaT.z > 1e-4) ? ((1.0 - transmittance.z) / safeDenom.z) : depth);

    // Incoming photon travels along -sunDir; outgoing photon travels to camera along viewDir.
    float cosTheta = dot(viewDir, -sunDir);
    float phase = KiteWaterHenyeyGreensteinPhase(cosTheta, phaseG);
    float3 inScatter = sigmaS * columnIntegral * (max(sunColor, 0.0) * phase + max(ambientColor, 0.0) * (0.25 * KITE_WATER_INV_PI));

    float3 underwater = max(refractedSceneColor, 0.0) * transmittance + max(inScatter, 0.0);
    return underwater * (1.0 - saturate(fresnel)) + max(surfaceSpecularReflection, 0.0);
}

#endif // KITE_WATER_OPTICAL_COMMON_HLSLI
