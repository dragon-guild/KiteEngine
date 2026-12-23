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

#ifndef KITE_TRANSLUCENCY_LIGHTING_COMMON_INCLUDED
#define KITE_TRANSLUCENCY_LIGHTING_COMMON_INCLUDED

// Lightweight isotropic lighting path for TranslucencyLightingMode::VolumetricNonDirectional.
// Samples ambient SH (L0 from IBL irradiance or sun ambient) and froxel volumetric media
// lighting at the pixel without clustered-light loops, VSM/shadow walks, or GGX specular.

float3 KiteSampleFroxelVolumetricLight(float2 screenUV, float fogViewDepth, out bool hasFroxelLight) {
    hasFroxelLight = false;
    if (u_FogParams.x <= 0.0 ||
        u_FogGridParams.z <= 0.0 ||
        u_FogDepthParams.x <= 0.0 ||
        u_FogDepthParams.y <= 0.0 ||
        fogViewDepth <= u_FogDepthParams.y) {
        return float3(0.0, 0.0, 0.0);
    }
    float sliceZ = saturate(log(max(fogViewDepth, u_FogDepthParams.y) / u_FogDepthParams.y) / u_FogDepthParams.x);
    float3 uvw = float3(saturate(screenUV), clamp(sliceZ, 0.5 / max(u_FogGridParams.z, 1.0), 1.0 - 0.5 / max(u_FogGridParams.z, 1.0)));
    float4 media = u_FroxelMedia.SampleLevel(KITE_FOG_SAMPLER, uvw, 0.0);
    if (media.a <= 1e-5) {
        return float3(0.0, 0.0, 0.0);
    }
    float3 denom = max(media.a * max(u_FogAlbedo.rgb, float3(1e-3, 1e-3, 1e-3)), float3(1e-5, 1e-5, 1e-5));
    float3 incoming = max(media.rgb / denom, float3(0.0, 0.0, 0.0));
    hasFroxelLight = true;
    return max(incoming - max(u_FogAmbientRadiance.rgb, float3(0.0, 0.0, 0.0)), float3(0.0, 0.0, 0.0)) * 4.0;
}

ForwardSurfaceEval KiteEvaluateVolumetricNonDirectionalLighting(MaterialSurface surface, KiteSurfaceLightingInput input) {
    float4 albedo = float4(max(surface.BaseColor, float3(0.0, 0.0, 0.0)), saturate(input.Alpha));
    float3 emissive = max(surface.Emission, float3(0.0, 0.0, 0.0));
    float ao = saturate(surface.AO);
    float envIntensity = max(u_LightReserved[0].y, 0.0);

    float3 ambientIrr = max(u_SunLight.AmbientColor.rgb, float3(0.0, 0.0, 0.0)) * envIntensity;
    if (u_LightCounts.w == 1u && input.EnvToggle > 0.5) {
        float3 irrUp = u_IrradianceMap.SampleLevel(u_EnvironmentSampler, RotateEnvironmentDirection(float3(0.0, 1.0, 0.0)), 0.0).rgb;
        float3 irrDown = u_IrradianceMap.SampleLevel(u_EnvironmentSampler, RotateEnvironmentDirection(float3(0.0, -1.0, 0.0)), 0.0).rgb;
        ambientIrr = 0.5 * max(irrUp + irrDown, float3(0.0, 0.0, 0.0)) * envIntensity;
    }

    float2 screenUV = input.PositionCS.xy * u_FogScreenSize.zw;
    bool hasFroxel = false;
    float3 directIrr = KiteSampleFroxelVolumetricLight(screenUV, input.FogViewDepth, hasFroxel);
    if (!hasFroxel && u_LightCounts.z > 0u) {
        float sunLux = max(u_SunLight.DirectionAndIlluminance.w, 0.0);
        if (!input.LegacyLuxThreshold || sunLux > 10.0) {
            directIrr = max(u_SunLight.ColorAndAmbient.rgb, float3(0.0, 0.0, 0.0)) *
                        (sunLux * DIRECT_LUX_TO_RADIANCE * 0.25 * BRDF_DIFFUSE_NORMALIZATION);
        }
    }

    float3 diffuseTotal = clamp(albedo.rgb * (ambientIrr * ao + directIrr), 0.0, 65000.0);
    float3 crispEmissive = clamp(emissive, 0.0, 65000.0);
    float3 color = input.IsAlphaComposite
        ? (diffuseTotal * albedo.a + crispEmissive)
        : (diffuseTotal + crispEmissive);
    color = clamp(color, 0.0, 65000.0);

#if !defined(KITE_VIS_SIMPLE_PBR_FAST_PATH) || (KITE_VIS_SIMPLE_PBR_FAST_PATH == 0)
    if (input.ApplyForwardFog && !input.HasRefractionBackdrop) {
        bool suppressAdd = input.IsAdditive || (u_FogParams.w > 0.5);
        float addWeight = suppressAdd ? 0.0 : (input.IsAlphaComposite ? albedo.a : 1.0);
        if (u_FogParams.x > 0.0) {
            float4 fogSample = EvaluateFroxelFogSample(u_FroxelIntegrated, u_FroxelMedia, KITE_FOG_SAMPLER,
                screenUV, input.FogViewDepth, u_FogInvView, u_FogInvProjection,
                u_FogParams, u_FogGridParams, u_FogDepthParams);
            color = clamp(color * fogSample.a + fogSample.rgb * addWeight, 0.0, 65000.0);
            diffuseTotal = clamp(diffuseTotal * fogSample.a, 0.0, 65000.0);
            crispEmissive = clamp(crispEmissive * fogSample.a + fogSample.rgb * addWeight, 0.0, 65000.0);
        }
#ifdef KITE_HAS_AERIAL_PERSPECTIVE_RESOURCES
        if (u_FogTemporalParams.z > 0.0 && u_FogTemporalParams.w > 0.0) {
            KiteAerialPerspectiveSample apSample = KiteEvaluateAerialAndCrepuscular(
                u_AerialPerspectiveLUT, u_AerialTransmittanceLUT, u_CloudShadowMap, KITE_FOG_SAMPLER,
                screenUV, input.FogViewDepth, u_FogInvView, u_FogInvProjection, u_FogGridParams,
                u_FogSunDirectionIntensity, u_FogTemporalParams, u_FogCloudShadowParams, u_FogAerialExtraParams);
            float3 apAdd = apSample.Inscatter * addWeight;
            color = clamp(color * apSample.Transmittance + apAdd, 0.0, 65000.0);
            diffuseTotal = clamp(diffuseTotal * apSample.Transmittance, 0.0, 65000.0);
            crispEmissive = clamp(crispEmissive * apSample.Transmittance + apAdd, 0.0, 65000.0);
        }
#endif
    }
#endif

    if (u_CameraPosition.w <= 0.0) {
        const float a = 2.51;
        const float b = 0.03;
        const float c = 2.43;
        const float d = 0.59;
        const float e = 0.14;
        color = saturate((color * (a * color + b)) / (color * (c * color + d) + e));
        color = pow(color, float3(1.0 / 2.2, 1.0 / 2.2, 1.0 / 2.2));
    }

    return MakeForwardSurfaceEval(
        float4(color, albedo.a),
        float3(0.0, 0.0, 0.0),
        float3(0.0, 0.0, 0.0),
        1.0,
        0.0,
        float3(0.0, 0.0, 0.0),
        float4(0.0, 0.0, 0.0, 0.0),
        crispEmissive);
}

#endif // KITE_TRANSLUCENCY_LIGHTING_COMMON_INCLUDED
