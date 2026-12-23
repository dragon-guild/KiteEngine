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
// KiteEngine — Volumetric Clouds, M32 Wind Advection & 512x512 CloudShadowMap
// Upgraded to Spherical Planet Shell, Domain-Warped 2D Weather Map,
// Anisotropic Multi-Octave fBM, High-Altitude Cirrus, 3-Octave Multi-Scattering,
// and Hillaire 2020 SkyViewLUT Ambient / Aerial Perspective
// Dual-compiled for Direct3D 12 (DXIL 6.0) & Vulkan 1.3 (SPIR-V)
// Entry points:
//   - VSCloudShadowMap / PSCloudShadowMap (512x512 R8_UNORM directional shadow)
//   - CSVolumetricClouds                  (Half-res RGBA16F AsyncCompute raymarch)
//   - VSCloudComposite / PSCloudComposite (Fullscreen hardware premul-alpha blend)
// =============================================================================

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#include "KiteDepthCommon.hlsli"
#include "WindCommon.hlsli"
#include "AtmosphereCommon.hlsli"

cbuffer VolumetricCloudConstants : register(b0, space0) {
    float4x4 u_InvViewProjection;
    float4x4 u_PrevViewProjection;
    float4   u_CameraPosAndTime;       // xyz = camera world pos (m), w = wind/scene time (s)
    float4   u_SunDirAndIntensity;     // xyz = normalized dir toward sun, w = sun intensity scale
    float4   u_SunColorAndDay;         // rgb = sun color, w = day factor [0..1]
    float4   u_CloudAlbedoAndCoverage; // rgb = cloud albedo, w = coverage [0..1]
    float4   u_CloudShapeParams;       // x = bottomKm, y = topKm, z = density, w = detailErosion
    float4   u_CloudOpticalParams;     // x = silverIntensity, y = silverSpread, z = multiScatter, w = windSpeedScale
    float4   u_CloudShadowParams;      // x = originX (m), y = originZ (m), z = invExtent (1/m), w = shadowIntensity
    float4   u_ScreenAndTemporal;      // x = fullWidth, y = fullHeight, z = temporalBlend, w = maxSteps
    float4   u_PlanetAndFlags;         // x = planetRadiusKm, y = hasHistory (0/1), z = frameIndex, w = useAtmoLUT (0/1)
};

#if defined(KITE_CLOUD_PASS_RAYMARCH)
Texture2D<float>  u_SceneDepth       : register(t0, space1);
Texture2D<float4> u_PrevCloudColor   : register(t1, space1);
Texture2D<float4> u_SkyViewLUT       : register(t2, space1);
Texture2D<float4> u_TransmittanceLUT : register(t3, space1);
SamplerState      u_LinearClamp      : register(s0, space1);
#if defined(__spirv__)
[[vk::image_format("rgba16f")]]
#endif
RWTexture2D<float4> u_OutCloudColor  : register(u0, space2);
#elif defined(KITE_CLOUD_PASS_COMPOSITE)
Texture2D<float4> u_CurrCloudColor   : register(t0, space1);
Texture2D<float>  u_SceneDepth       : register(t1, space1);
SamplerState      u_LinearClamp      : register(s0, space1);
#endif

// =============================================================================
// Fast Value/Gradient Noise, Rotated-Octave fBM & Spherical Geometry Helpers
// =============================================================================
float CloudHash21(float2 p) {
    float3 p3 = frac(float3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return frac((p3.x + p3.y) * p3.z);
}

float CloudHash31(float3 p) {
    p = frac(p * float3(0.1031, 0.1030, 0.0973));
    p += dot(p, p.yxz + 33.33);
    return frac((p.x + p.y) * p.z);
}

float CloudValueNoise2D(float2 x) {
    float2 i = floor(x);
    float2 f = frac(x);
    float2 u = f * f * (3.0 - 2.0 * f);

    float n00 = CloudHash21(i + float2(0.0, 0.0));
    float n10 = CloudHash21(i + float2(1.0, 0.0));
    float n01 = CloudHash21(i + float2(0.0, 1.0));
    float n11 = CloudHash21(i + float2(1.0, 1.0));

    return lerp(lerp(n00, n10, u.x), lerp(n01, n11, u.x), u.y);
}

float CloudValueNoise3D(float3 x) {
    float3 i = floor(x);
    float3 f = frac(x);
    float3 u = f * f * (3.0 - 2.0 * f);

    float n000 = CloudHash31(i + float3(0.0, 0.0, 0.0));
    float n100 = CloudHash31(i + float3(1.0, 0.0, 0.0));
    float n010 = CloudHash31(i + float3(0.0, 1.0, 0.0));
    float n110 = CloudHash31(i + float3(1.0, 1.0, 0.0));
    float n001 = CloudHash31(i + float3(0.0, 0.0, 1.0));
    float n101 = CloudHash31(i + float3(1.0, 0.0, 1.0));
    float n011 = CloudHash31(i + float3(0.0, 1.0, 1.0));
    float n111 = CloudHash31(i + float3(1.0, 1.0, 1.0));

    float nx00 = lerp(n000, n100, u.x);
    float nx10 = lerp(n010, n110, u.x);
    float nx01 = lerp(n001, n101, u.x);
    float nx11 = lerp(n011, n111, u.x);

    float nxy0 = lerp(nx00, nx10, u.y);
    float nxy1 = lerp(nx01, nx11, u.y);
    return lerp(nxy0, nxy1, u.z);
}

float CloudFBM2D3(float2 p) {
    static const float2x2 rot = float2x2(0.80, -0.60, 0.60, 0.80);
    float a = 0.50;
    float s = 0.0;
    s += a * CloudValueNoise2D(p); p = mul(rot, p) * 2.03 + float2(11.3, 7.1); a *= 0.50;
    s += a * CloudValueNoise2D(p); p = mul(rot, p) * 2.01 + float2(5.7, 13.9); a *= 0.50;
    s += a * CloudValueNoise2D(p);
    return s * 1.1428571;
}

float CloudFBM2D4(float2 p) {
    static const float2x2 rot = float2x2(0.80, -0.60, 0.60, 0.80);
    float a = 0.50;
    float s = 0.0;
    s += a * CloudValueNoise2D(p); p = mul(rot, p) * 2.02 + float2(3.7, 9.2);  a *= 0.50;
    s += a * CloudValueNoise2D(p); p = mul(rot, p) * 2.03 + float2(13.1, 4.3); a *= 0.50;
    s += a * CloudValueNoise2D(p); p = mul(rot, p) * 2.01 + float2(7.9, 17.5); a *= 0.50;
    s += a * CloudValueNoise2D(p);
    return s * 1.0666667;
}

float CloudFBM3(float3 p) {
    static const float2x2 rotXZ = float2x2(0.80, -0.60, 0.60, 0.80);
    float a = 0.50;
    float s = 0.0;
    s += a * CloudValueNoise3D(p);
    p.xz = mul(rotXZ, p.xz); p = p * 2.03 + float3(17.1, 9.3, 11.7); a *= 0.50;
    s += a * CloudValueNoise3D(p);
    p.xz = mul(rotXZ, p.xz); p = p * 2.01 + float3(5.3, 13.7, 19.1); a *= 0.50;
    s += a * CloudValueNoise3D(p);
    return s * 1.1428571;
}

float CloudFBM3Detail(float3 p) {
    static const float2x2 rotXZ = float2x2(0.60, -0.80, 0.80, 0.60);
    float s = 0.6666667 * CloudValueNoise3D(p);
    p.xz = mul(rotXZ, p.xz);
    p = p * 2.13 + float3(23.1, 15.7, 7.9);
    s += 0.3333333 * CloudValueNoise3D(p);
    return s;
}

float CloudRemap(float val, float oldMin, float oldMax, float newMin, float newMax) {
    float t = saturate((val - oldMin) / max(oldMax - oldMin, 1e-5));
    return lerp(newMin, newMax, t);
}

// Ray-sphere intersection against origin-centered sphere of radius rad.
// Returns (tNear, tFar), or (-1, -1) on miss.
float2 CloudRaySphere(float3 ro, float3 rd, float rad) {
    float b = dot(ro, rd);
    float c = dot(ro, ro) - rad * rad;
    float disc = b * b - c;
    if (disc < 0.0) {
        return float2(-1.0, -1.0);
    }
    float s = sqrt(max(disc, 0.0));
    return float2(-b - s, -b + s);
}

float3 GetCloudWindVelocity() {
    if (g_WindEnabled != 0u && g_WindGlobalDirAndSpeed.w > 1e-4) {
        return KiteWindSafeNormalize(g_WindGlobalDirAndSpeed.xyz, float3(1.0, 0.0, 0.0)) * g_WindGlobalDirAndSpeed.w;
    }
    return float3(8.0, 0.0, 3.0);
}

// =============================================================================
// Macro 2D Domain-Warped Weather Map + Multi-Type Vertical Height Profiles
// =============================================================================
void SampleCloudWeather(float2 worldXZ, float3 windOffset, out float outCoverage, out float outCloudType) {
    float2 macroP = (worldXZ + windOffset.xz) * 0.000045;

    // Warp along wind-sheared large-scale flow so clouds stretch into broad natural banks
    float2 warp = float2(
        CloudFBM2D3(macroP * 0.72 + float2(1.7, 9.2)),
        CloudFBM2D3(macroP * 0.72 + float2(8.3, 2.8))
    ) * 2.0 - 1.0;

    float2 p = macroP + warp * 0.42;
    float macroNoise = CloudFBM2D4(p);
    float streakNoise = CloudValueNoise2D(float2(p.x * 0.55 + p.y * 0.25, p.y * 1.45 - p.x * 0.35));
    float weatherField = saturate(lerp(macroNoise, streakNoise, 0.30));

    float userCov = saturate(u_CloudAlbedoAndCoverage.w);
    // Smooth mapping that preserves open sky corridors at ~0.46 while yielding full overcast at >= 0.78
    float center = 1.0 - userCov;
    float localCov = saturate((weatherField - center * 0.72) / max(1.0 - center * 0.55, 0.15));
    localCov = smoothstep(0.05, 0.92, localCov);
    outCoverage = saturate(lerp(localCov, max(localCov, userCov), smoothstep(0.60, 0.95, userCov)));

    outCloudType = saturate(CloudFBM2D3(p * 0.55 + float2(19.4, 31.2)) * 1.25 - 0.12);
}

float CloudHeightProfile(float h, float cloudType) {
    // 0: thin wispy flat stratus/altostratus; 0.5: stratocumulus; 1: fuller cumulus banks
    float stratus = smoothstep(0.02, 0.16, h) * smoothstep(0.55, 0.22, h);
    float stratocu = smoothstep(0.04, 0.20, h) * smoothstep(0.84, 0.44, h);
    float cumulus = smoothstep(0.05, 0.22, h) * smoothstep(0.98, 0.58, h);

    float lowBlend = lerp(stratus, stratocu, saturate(cloudType * 2.0));
    return lerp(lowBlend, cumulus, saturate((cloudType - 0.5) * 2.0));
}

float SampleCloudDensity(float3 worldPosM, float altM, bool includeDetail) {
    float bottomM = u_CloudShapeParams.x * 1000.0;
    float topM = max(u_CloudShapeParams.y * 1000.0, bottomM + 200.0);
    if (altM <= bottomM || altM >= topM) {
        return 0.0;
    }
    float h = saturate((altM - bottomM) / (topM - bottomM));

    float3 driftVel = GetCloudWindVelocity();
    float3 windOffset = driftVel * (u_CameraPosAndTime.w * u_CloudOpticalParams.w * 20.0);
    float2 driftDir = normalize(float2(driftVel.x, driftVel.z) + float2(1e-4, 0.0));

    float localCoverage = 0.0;
    float cloudType = 0.5;
    SampleCloudWeather(worldPosM.xz, windOffset, localCoverage, cloudType);
    if (localCoverage <= 0.002) {
        return 0.0;
    }

    float heightGrad = CloudHeightProfile(h, cloudType);
    if (heightGrad <= 0.002) {
        return 0.0;
    }

    // Subtle wind shear tilts cloud tops naturally downwind
    float3 shearedPos = worldPosM + windOffset + float3(driftDir.x, 0.0, driftDir.y) * (h * 420.0);
    float3 shapeCoord = float3(shearedPos.x * 0.00017, altM * 0.00046, shearedPos.z * 0.00017);

    float n3 = CloudFBM3(shapeCoord);
    float softBillow = 1.0 - abs(2.0 * n3 - 1.0);
    float baseShape = saturate(lerp(n3, softBillow, 0.26));

    float shaped = saturate(baseShape * heightGrad);
    float cloud = CloudRemap(shaped, 1.0 - localCoverage, 1.0, 0.0, 1.0);

    if (includeDetail && cloud > 0.002 && u_CloudShapeParams.w > 0.0) {
        float3 detailCoord = float3(
            (shearedPos.x + windOffset.x * 0.35) * 0.00085,
            altM * 0.00125,
            (shearedPos.z + windOffset.z * 0.35) * 0.00085
        );
        float detail = CloudFBM3Detail(detailCoord);
        float erodeStrength = u_CloudShapeParams.w * lerp(0.55, 0.28, h);
        cloud = CloudRemap(cloud, detail * erodeStrength * (1.0 - cloud * 0.55), 1.0, 0.0, 1.0);
    }

    return cloud * max(u_CloudShapeParams.z, 0.0);
}

float CloudPhaseHG(float cosTheta, float g) {
    float cg = clamp(g, -0.92, 0.92);
    float g2 = cg * cg;
    return (1.0 - g2) / max(4.0 * float(M_PI) * pow(max(1.0 + g2 - 2.0 * cg * cosTheta, 1e-4), 1.5), 1e-5);
}

float CloudDualLobePhase(float cosTheta, float octaveScale) {
    float forwardG = clamp((0.45 + 0.40 * u_CloudOpticalParams.y) * octaveScale, 0.15, 0.90);
    float backG = -0.25 * octaveScale;
    float silverBoost = u_CloudOpticalParams.x * 0.35 * octaveScale;
    return lerp(CloudPhaseHG(cosTheta, backG), CloudPhaseHG(cosTheta, forwardG), 0.72)
         + CloudPhaseHG(cosTheta, min(forwardG + 0.06, 0.93)) * silverBoost;
}

float CloudHashScreen(int2 px, uint frameIndex) {
    float2 p = float2(px) + float2(float(frameIndex & 63u) * 5.588238, float((frameIndex >> 2u) & 63u) * 7.13241);
    return frac(52.9829189 * frac(dot(p, float2(0.06711056, 0.00583715))));
}

// =============================================================================
// Fullscreen Triangle Vertex Shader
// =============================================================================
struct CloudVSOut {
    float4 Position : SV_Position;
    float2 UV       : TEXCOORD0;
};

CloudVSOut FullscreenCloudVS(uint vertexID : SV_VertexID) {
    CloudVSOut o;
    float2 uv = float2((vertexID << 1) & 2, vertexID & 2);
    o.Position = float4(uv * 2.0 - 1.0, 0.0, 1.0);
    o.UV = float2(uv.x, 1.0 - uv.y);
    return o;
}

CloudVSOut VSCloudShadowMap(uint vertexID : SV_VertexID) {
    return FullscreenCloudVS(vertexID);
}

CloudVSOut VSCloudComposite(uint vertexID : SV_VertexID) {
    return FullscreenCloudVS(vertexID);
}

// =============================================================================
// Pass 1: 512x512 R8_UNORM Cloud Shadow Map (Directional Sun Transmittance)
// =============================================================================
float4 PSCloudShadowMap(CloudVSOut input) : SV_Target {
    if (u_CloudAlbedoAndCoverage.w <= 0.001 || u_CloudShapeParams.z <= 0.0001 || u_CloudShadowParams.w <= 0.001) {
        return float4(1.0, 1.0, 1.0, 1.0);
    }

    float extent = 1.0 / max(u_CloudShadowParams.z, 1e-6);
    float2 worldXZ = u_CloudShadowParams.xy + input.UV * extent;
    float3 sunDir = normalize(u_SunDirAndIntensity.xyz);
    if (sunDir.y <= 0.02) {
        return float4(1.0, 1.0, 1.0, 1.0);
    }

    float bottomM = u_CloudShapeParams.x * 1000.0;
    float topM = max(u_CloudShapeParams.y * 1000.0, bottomM + 200.0);
    float3 rayDir = normalize(float3(sunDir.x, max(sunDir.y, 0.14), sunDir.z));
    float t0 = bottomM / rayDir.y;
    float t1 = topM / rayDir.y;
    const uint kShadowSteps = 8u;
    float dt = (t1 - t0) / float(kShadowSteps);
    float3 ro = float3(worldXZ.x, 0.0, worldXZ.y);

    float tau = 0.0;
    for (uint i = 0u; i < kShadowSteps; ++i) {
        float t = t0 + (float(i) + 0.5) * dt;
        float3 samplePos = ro + rayDir * t;
        float d = SampleCloudDensity(samplePos, samplePos.y, false);
        tau += d * dt;
    }

    float rawTrans = exp(-tau * 0.85);
    float vis = lerp(1.0, saturate(rawTrans), saturate(u_CloudShadowParams.w));
    return float4(vis, vis, vis, 1.0);
}

// =============================================================================
// Pass 2: Half-Resolution Temporal Volumetric Cloud Raymarch (AsyncCompute)
// =============================================================================
#if defined(KITE_CLOUD_PASS_RAYMARCH)
float2 CloudSkyTransmittanceUV(float r, float mu, float groundR, float topR) {
    return AtmoTransmittanceTexelUV(r, mu, groundR, topR);
}

float3 SampleCloudSkyLUT(float3 dir, float camAltKm, float groundR) {
    float outLat = 0.0;
    float outHorizonLat = 0.0;
    float rKm = groundR + max(camAltKm, 0.005);
    float2 uv = AtmoSkyViewDirToUV(normalize(dir), rKm, groundR, outLat, outHorizonLat);
    return max(u_SkyViewLUT.SampleLevel(u_LinearClamp, uv, 0.0).rgb, 0.0);
}

float MixPowderAndScatter(float powder, float litFrac) {
    // Keep soft silver powder edges on sunlit side while letting dark shadow cores receive multi-scatter
    return lerp(0.85, 0.68 + 0.32 * powder, litFrac);
}

float ComputeCloudLightEnergy(
    float3 samplePosM, float3 camPosM, float planetRadiusM, float3 sunDir,
    float cosTheta, float localDensity, float stepDt) {
    float3 stepDir = normalize(float3(sunDir.x, max(sunDir.y, 0.05), sunDir.z));
    float stepDists[5] = { 55.0, 150.0, 340.0, 720.0, 1400.0 };
    float lightTau = 0.0;
    [unroll]
    for (uint i = 0u; i < 5u; ++i) {
        float3 p = samplePosM + stepDir * stepDists[i];
        float3 rel = float3(p.x - camPosM.x, planetRadiusM + p.y, p.z - camPosM.z);
        float altM = length(rel) - planetRadiusM;
        float d = SampleCloudDensity(p, altM, false);
        float seg = (i == 0u) ? stepDists[0] : (stepDists[i] - stepDists[i - 1u]);
        lightTau += d * seg;
    }

    float multi = saturate(u_CloudOpticalParams.z);
    float phase0 = CloudDualLobePhase(cosTheta, 1.0);
    float phase1 = CloudDualLobePhase(cosTheta, 0.55);

    // Hillaire 2020 3-octave multi-scattering approximation (energy-conserving soft lobes)
    float e0 = exp(-lightTau) * phase0;
    float e1 = 0.52 * exp(-lightTau * 0.42) * phase1 * (0.35 + 0.65 * multi);
    float e2 = 0.28 * exp(-lightTau * 0.16) * (1.0 / (4.0 * float(M_PI))) * multi;

    float powder = 1.0 - exp(-localDensity * stepDt * 2.2) * 0.35;
    float selfShadow = MixPowderAndScatter(powder, saturate(1.0 - lightTau * 0.15));
    return max((e0 + e1 + e2) * selfShadow, 0.0);
}

float4 EvaluateHighAltitudeCirrus(
    float3 sphereCam, float3 camPosM, float3 rayDir, float planetRadiusM, float maxSceneDistM,
    float3 sunDir, float3 sunIrradiance, float3 skyAtRay, float dayFactor) {
    if (rayDir.y <= 0.01 || u_CloudAlbedoAndCoverage.w <= 0.01) {
        return float4(0.0, 0.0, 0.0, 1.0);
    }
    float rCirrus = planetRadiusM + 9500.0;
    float2 hit = CloudRaySphere(sphereCam, rayDir, rCirrus);
    if (hit.y <= 0.0 || hit.y > maxSceneDistM || hit.y > 160000.0) {
        return float4(0.0, 0.0, 0.0, 1.0);
    }
    float t = hit.y;
    float3 wp = camPosM + rayDir * t;
    float3 driftVel = GetCloudWindVelocity();
    float3 windOffset = driftVel * (u_CameraPosAndTime.w * u_CloudOpticalParams.w * 24.0);
    float2 cirrusUV = (wp.xz + windOffset.xz * 1.1) * 0.000065;

    float nBase = CloudFBM2D4(float2(cirrusUV.x * 0.65 + cirrusUV.y * 0.35, cirrusUV.y * 1.75 - cirrusUV.x * 0.45));
    float nWisps = CloudFBM2D3(cirrusUV * 3.1 + float2(nBase * 1.4, -nBase * 0.9));
    float cirrusMask = smoothstep(0.48, 0.85, nBase * 0.65 + nWisps * 0.35);
    float userGate = smoothstep(0.05, 0.35, u_CloudAlbedoAndCoverage.w);
    float elevationFade = smoothstep(0.01, 0.08, rayDir.y);
    float alpha = saturate(cirrusMask * 0.24 * userGate * elevationFade);
    if (alpha <= 0.002) {
        return float4(0.0, 0.0, 0.0, 1.0);
    }

    float cosTheta = dot(rayDir, sunDir);
    float forwardMie = lerp(0.08, 0.38, pow(saturate(cosTheta), 4.0));
    float3 lit = u_CloudAlbedoAndCoverage.rgb * (sunIrradiance * (0.08 + forwardMie) + skyAtRay * (0.35 + 0.35 * dayFactor));
    float aerial = 1.0 - exp(-t * 0.000018);
    float3 finalCol = lerp(lit, skyAtRay, saturate(aerial * 0.65));
    return float4(max(finalCol * alpha, 0.0), 1.0 - alpha);
}

[numthreads(8, 8, 1)]
void CSVolumetricClouds(uint3 dtid : SV_DispatchThreadID) {
    uint fullW = max((uint)u_ScreenAndTemporal.x, 1u);
    uint fullH = max((uint)u_ScreenAndTemporal.y, 1u);
    uint halfW = max((fullW + 1u) / 2u, 1u);
    uint halfH = max((fullH + 1u) / 2u, 1u);
    if (dtid.x >= halfW || dtid.y >= halfH) {
        return;
    }

    if (u_CloudAlbedoAndCoverage.w <= 0.001 || u_CloudShapeParams.z <= 0.0001) {
        u_OutCloudColor[dtid.xy] = float4(0.0, 0.0, 0.0, 1.0);
        return;
    }

    float2 uv = (float2(dtid.xy) + 0.5) / float2(halfW, halfH);
    float2 ndc = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
    float4 nearPosH = mul(u_InvViewProjection, float4(ndc, KiteNearDepth, 1.0));
    float4 midPosH  = mul(u_InvViewProjection, float4(ndc, 0.5, 1.0));
    float3 nearPos  = nearPosH.xyz / (abs(nearPosH.w) > 1e-6 ? nearPosH.w : 1.0);
    float3 midPos   = midPosH.xyz  / (abs(midPosH.w)  > 1e-6 ? midPosH.w  : 1.0);
    float3 rayDir   = normalize(midPos - nearPos);
    float3 camPos   = u_CameraPosAndTime.xyz;

    int2 fullPx = clamp(int2(dtid.xy * 2u), int2(0, 0), int2(fullW - 1u, fullH - 1u));
    float sceneDepth = u_SceneDepth.Load(int3(fullPx, 0));
    float maxSceneDistM = 1e6;
    if (!KiteIsSkyDepth(sceneDepth)) {
        float4 sceneH = mul(u_InvViewProjection, float4(ndc, sceneDepth, 1.0));
        float3 sceneWP = sceneH.xyz / (abs(sceneH.w) > 1e-6 ? sceneH.w : 1.0);
        maxSceneDistM = length(sceneWP - camPos);
    }

    float groundR = max(u_PlanetAndFlags.x, 100.0);
    float planetRadiusM = groundR * 1000.0;
    float bottomM = u_CloudShapeParams.x * 1000.0;
    float topM = max(u_CloudShapeParams.y * 1000.0, bottomM + 200.0);
    float rInner = planetRadiusM + bottomM;
    float rOuter = planetRadiusM + topM;

    float camAltM = max(camPos.y, 0.0);
    float3 sphereCam = float3(0.0, planetRadiusM + camAltM, 0.0);
    float rCam = sphereCam.y;

    // Curved spherical shell intersection (supports below, inside, and above cloud layer)
    float tEnter = 0.0;
    float tExit = 0.0;
    float2 hitGround = CloudRaySphere(sphereCam, rayDir, planetRadiusM);
    float2 hitInner = CloudRaySphere(sphereCam, rayDir, rInner);
    float2 hitOuter = CloudRaySphere(sphereCam, rayDir, rOuter);

    if (rCam < rInner) {
        if (hitGround.x > 0.0) {
            u_OutCloudColor[dtid.xy] = float4(0.0, 0.0, 0.0, 1.0);
            return;
        }
        tEnter = max(hitInner.y, 0.0);
        tExit = max(hitOuter.y, 0.0);
    } else if (rCam <= rOuter) {
        tEnter = 0.0;
        if (hitInner.x > 0.0) {
            tExit = hitInner.x;
        } else {
            tExit = max(hitOuter.y, 0.0);
        }
    } else {
        if (hitOuter.y <= 0.0) {
            u_OutCloudColor[dtid.xy] = float4(0.0, 0.0, 0.0, 1.0);
            return;
        }
        tEnter = max(hitOuter.x, 0.0);
        tExit = (hitInner.x > 0.0) ? min(hitInner.x, hitOuter.y) : hitOuter.y;
    }

    tEnter = max(tEnter, 0.0);
    tExit = min(tExit, min(tEnter + 85000.0, maxSceneDistM));
    if (tExit <= tEnter + 1.0) {
        u_OutCloudColor[dtid.xy] = float4(0.0, 0.0, 0.0, 1.0);
        return;
    }

    uint steps = clamp((uint)u_ScreenAndTemporal.w, 16u, 96u);
    float baseDt = (tExit - tEnter) / float(steps);
    float jitter = CloudHashScreen(int2(dtid.xy), (uint)u_PlanetAndFlags.z);

    float3 sunDir = normalize(u_SunDirAndIntensity.xyz);
    float cosTheta = dot(rayDir, sunDir);
    float dayFactor = saturate(u_SunColorAndDay.w);

    float3 sunIrradiance = max(u_SunColorAndDay.rgb, 0.0) * max(u_SunDirAndIntensity.w, 0.0) * 5.5;
    float camAltKm = max(camPos.y * 0.001 + 0.05, 0.05);
    float3 skyZenith = lerp(float3(0.015, 0.025, 0.05), float3(0.30, 0.48, 0.80), dayFactor);
    float3 skyHorizon = lerp(float3(0.010, 0.015, 0.03), float3(0.55, 0.68, 0.82), dayFactor);
    float3 skyAtRay = skyHorizon;

    if (u_PlanetAndFlags.w > 0.5) {
        float topR = groundR + 100.0;
        float r = groundR + camAltKm;
        float2 transUV = CloudSkyTransmittanceUV(r, sunDir.y, groundR, topR);
        sunIrradiance *= max(u_TransmittanceLUT.SampleLevel(u_LinearClamp, transUV, 0.0).rgb, 0.0);

        skyZenith = SampleCloudSkyLUT(float3(0.0, 1.0, 0.0), camAltKm, groundR);
        float3 horizDir = normalize(float3(rayDir.x, 0.06, rayDir.z) + float3(1e-5, 0.0, 0.0));
        skyHorizon = SampleCloudSkyLUT(horizDir, camAltKm, groundR);
        skyAtRay = SampleCloudSkyLUT(float3(rayDir.x, max(rayDir.y, 0.005), rayDir.z), camAltKm, groundR);
    }

    float3 ambientTop = skyZenith * 0.72 + skyHorizon * 0.28;
    float3 ambientBot = skyHorizon * 0.48 + skyZenith * 0.16 + float3(0.08, 0.09, 0.07) * dayFactor;

    float3 accumL = float3(0.0, 0.0, 0.0);
    float transmittance = 1.0;
    float weightSum = 0.0;
    float weightedDist = 0.5 * (tEnter + tExit);

    // Lightweight empty-space marching with single step-back on first cloud contact
    float t = tEnter + jitter * baseDt;
    bool inEmpty = true;
    for (uint s = 0u; s < steps && t < tExit; ++s) {
        if (transmittance < 0.015) break;

        float3 sampleWP = camPos + rayDir * t;
        float3 rel = float3(sampleWP.x - camPos.x, planetRadiusM + sampleWP.y, sampleWP.z - camPos.z);
        float altM = length(rel) - planetRadiusM;

        if (inEmpty) {
            float coarse = SampleCloudDensity(sampleWP, altM, false);
            if (coarse <= 0.0005) {
                t += baseDt * 1.5;
                continue;
            }
            // Step back half a coarse stride on entry so leading cloud edge isn't skipped
            t = max(tEnter + jitter * baseDt * 0.25, t - baseDt * 0.75);
            inEmpty = false;
            sampleWP = camPos + rayDir * t;
            rel = float3(sampleWP.x - camPos.x, planetRadiusM + sampleWP.y, sampleWP.z - camPos.z);
            altM = length(rel) - planetRadiusM;
        }

        float density = SampleCloudDensity(sampleWP, altM, true);
        if (density > 0.0005) {
            float stepT = exp(-density * baseDt);
            float hFrac = saturate((altM - bottomM) / (topM - bottomM));
            float lightE = ComputeCloudLightEnergy(sampleWP, camPos, planetRadiusM, sunDir, cosTheta, density, baseDt);
            float3 amb = lerp(ambientBot, ambientTop, smoothstep(0.0, 0.85, hFrac)) * (0.45 + 0.55 * saturate(u_CloudOpticalParams.z));
            float3 scatter = u_CloudAlbedoAndCoverage.rgb * (sunIrradiance * lightE + amb);
            float integ = (1.0 - stepT);
            accumL += transmittance * scatter * integ;
            weightSum += transmittance * integ;
            weightedDist = (weightSum > 1e-4) ? lerp(weightedDist, t, (transmittance * integ) / weightSum) : t;
            transmittance *= stepT;
        } else {
            inEmpty = true;
        }
        t += baseDt;
    }

    // Blend distant clouds cleanly into the atmospheric SkyView color at the curved horizon
    float cloudAlpha = 1.0 - saturate(transmittance);
    float aerialFactor = 1.0 - exp(-max(weightedDist - 8000.0, 0.0) * 0.000024);
    float horizonBlend = 1.0 - smoothstep(0.0, 0.045, max(rayDir.y, 0.0));
    float skyMix = saturate(max(aerialFactor * 0.78, horizonBlend * 0.88));
    accumL = lerp(accumL, skyAtRay * cloudAlpha, skyMix);

    // High-altitude wispy cirrus layer composited behind the main cumulus/stratus layer
    if (transmittance > 0.03) {
        float4 cirrus = EvaluateHighAltitudeCirrus(
            sphereCam, camPos, rayDir, planetRadiusM, maxSceneDistM,
            sunDir, sunIrradiance, skyAtRay, dayFactor);
        accumL += transmittance * cirrus.rgb;
        transmittance *= cirrus.a;
    }

    float distFade = exp(-max(tEnter - 35000.0, 0.0) * 0.000035);
    float4 currCloud = float4(min(max(accumL * distFade, 0.0), 65000.0), lerp(1.0, saturate(transmittance), distFade));

    if (u_PlanetAndFlags.y > 0.5 && u_ScreenAndTemporal.z > 0.01) {
        float3 hitWP = camPos + rayDir * clamp(weightedDist, tEnter, tExit);
        float4 prevClip = mul(u_PrevViewProjection, float4(hitWP, 1.0));
        if (prevClip.w > 1e-4) {
            float2 prevNDC = prevClip.xy / prevClip.w;
            float2 prevUV = float2(prevNDC.x * 0.5 + 0.5, 0.5 - prevNDC.y * 0.5);
            if (all(prevUV >= float2(0.0, 0.0)) && all(prevUV <= float2(1.0, 1.0))) {
                float4 prevCloud = u_PrevCloudColor.SampleLevel(u_LinearClamp, prevUV, 0.0);
                float blend = clamp(u_ScreenAndTemporal.z, 0.0, 0.96);
                currCloud = lerp(currCloud, prevCloud, blend);
            }
        }
    }

    u_OutCloudColor[dtid.xy] = float4(min(max(currCloud.rgb, 0.0), 65000.0), saturate(currCloud.a));
}
#endif

// =============================================================================
// Pass 3: Hardware Premultiplied-Alpha Composite (Src = One, Dst = SrcAlpha)
// =============================================================================
#if defined(KITE_CLOUD_PASS_COMPOSITE)
float4 PSCloudComposite(CloudVSOut input) : SV_Target {
    if (u_CloudAlbedoAndCoverage.w <= 0.001 || u_CloudShapeParams.z <= 0.0001) {
        return float4(0.0, 0.0, 0.0, 1.0);
    }
    int2 fullMax = max(int2(u_ScreenAndTemporal.xy) - int2(1, 1), int2(0, 0));
    int2 px = clamp(int2(input.Position.xy), int2(0, 0), fullMax);
    float depth = u_SceneDepth.Load(int3(px, 0));
    if (!KiteIsSkyDepth(depth)) {
        float2 ndc = float2(input.UV.x * 2.0 - 1.0, 1.0 - input.UV.y * 2.0);
        float4 sceneH = mul(u_InvViewProjection, float4(ndc, depth, 1.0));
        float3 sceneWP = sceneH.xyz / (abs(sceneH.w) > 1e-6 ? sceneH.w : 1.0);
        float bottomM = u_CloudShapeParams.x * 1000.0;
        if (u_CameraPosAndTime.y < bottomM && sceneWP.y < bottomM - 5.0) {
            return float4(0.0, 0.0, 0.0, 1.0);
        }
    }
    float4 cloud = u_CurrCloudColor.SampleLevel(u_LinearClamp, input.UV, 0.0);
    return float4(min(max(cloud.rgb, 0.0), 65000.0), saturate(cloud.a));
}
#endif
