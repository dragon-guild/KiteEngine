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
// Kite Engine - HeterogeneousVolumeRaymarch.hlsl (M69-D0)
// Half-resolution ray-marched sparse 3D volume (density + temperature) with
// Reversed-Z depth termination, directional self-shadow, blackbody Kelvin->RGB
// emission, FroxelFog tinting, and edge-aware composite.
// Entry points: CSVolumeRaymarch, CSVolumeComposite
// =============================================================================

cbuffer HeterogeneousVolumeParams : register(b0, space0) {
    float4x4 u_InvViewProj;          // 64B
    float4   u_CameraPosAndTime;     // xyz = camera pos, w = frame jitter seed (64->80)
    float4   u_BoundsMinAndDensity;  // xyz = volume world min, w = density scale (80->96)
    float4   u_BoundsMaxAndStep;     // xyz = volume world max, w = step count (96->112)
    float4   u_SunDirAndShadow;      // xyz = direction toward sun, w = shadow strength (112->128)
    float4   u_SunColorAndTempScale; // xyz = sun rgb, w = blackbody kelvin scale (128->144)
    float4   u_FogColorAndIntensity; // xyz = fog tint rgb, w = blackbody intensity (144->160)
    float4   u_ViewportAndFlags;     // xy = outRes, z = useDepth(0/1), w = fogBlend (160->176)
    float4   u_Padding[5];           // pad to 256B
};

Texture3D<float2>   u_VolumeGrid  : register(t0, space1); // r = density, g = normalized temp [0..1]
Texture2D<float>    u_OpaqueDepth : register(t1, space1); // Reversed-Z depth (1=near, 0=far)
[[vk::image_format("rgba16f")]]
RWTexture2D<float4> u_OutVolume   : register(u2, space1); // rgb = radiance, a = transmittance
SamplerState        u_LinearClamp : register(s0, space1);

float InterleavedGradientNoise(float2 pos) {
    return frac(52.9829189f * frac(dot(pos, float2(0.06711056f, 0.00583715f))));
}

float2 IntersectAABB(float3 ro, float3 rd, float3 bmin, float3 bmax) {
    const float3 eps = select(abs(rd) < 1e-6f, float3(1e-6f, 1e-6f, 1e-6f), float3(0.0f, 0.0f, 0.0f));
    const float3 invD = 1.0f / (rd + eps);
    const float3 t0 = (bmin - ro) * invD;
    const float3 t1 = (bmax - ro) * invD;
    const float3 tmin = min(t0, t1);
    const float3 tmax = max(t0, t1);
    const float tNear = max(max(tmin.x, tmin.y), tmin.z);
    const float tFar = min(min(tmax.x, tmax.y), tmax.z);
    return float2(max(tNear, 0.0f), tFar);
}

float3 EvaluateBlackbodyRGB(float kelvin) {
    const float t = clamp(kelvin, 800.0f, 12000.0f) / 100.0f;
    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;
    if (t <= 66.0f) {
        g = clamp((99.4708025861f * log(max(1.0f, t)) - 161.1195681661f) / 255.0f, 0.0f, 1.0f);
        b = (t <= 19.0f) ? 0.0f : clamp((138.5177312231f * log(max(1.0f, t - 10.0f)) - 305.0447927307f) / 255.0f, 0.0f, 1.0f);
    } else {
        r = clamp((329.698727446f * pow(max(0.01f, t - 60.0f), -0.1332047592f)) / 255.0f, 0.0f, 1.0f);
        g = clamp((288.1221695283f * pow(max(0.01f, t - 60.0f), -0.0755148492f)) / 255.0f, 0.0f, 1.0f);
    }
    return float3(r * r, g * g, b * b);
}

float SampleShadowTransmittance(float3 worldPos, float3 bmin, float3 bmax, float3 sunDir, float densityScale) {
    const float3 ext = max(bmax - bmin, float3(1e-3f, 1e-3f, 1e-3f));
    const float stepLen = length(ext) * 0.12f;
    float opticalDepth = 0.0f;
    [unroll]
    for (int i = 1; i <= 4; ++i) {
        const float3 sp = worldPos + sunDir * (stepLen * (float)i);
        const float3 uvw = (sp - bmin) / ext;
        if (any(uvw < 0.0f) || any(uvw > 1.0f)) break;
        const float d = u_VolumeGrid.SampleLevel(u_LinearClamp, uvw, 0.0f).x;
        opticalDepth += d * densityScale * stepLen;
    }
    return exp(-opticalDepth);
}

[numthreads(8, 8, 1)]
void CSVolumeRaymarch(uint3 dtid : SV_DispatchThreadID) {
    const uint2 res = uint2((uint)u_ViewportAndFlags.x, (uint)u_ViewportAndFlags.y);
    if (dtid.x >= res.x || dtid.y >= res.y) return;

    const float2 uv = (float2(dtid.xy) + 0.5f) / max(float2(res), float2(1.0f, 1.0f));
    const float2 ndc = float2(uv.x * 2.0f - 1.0f, (1.0f - uv.y) * 2.0f - 1.0f);

    // Reconstruct world-space ray from InvViewProj (Reversed-Z: near=1, far=0)
    const float4 pNear = mul(u_InvViewProj, float4(ndc, 1.0f, 1.0f));
    const float4 pFar  = mul(u_InvViewProj, float4(ndc, 0.0f, 1.0f));
    const float3 worldNear = pNear.xyz / max(abs(pNear.w), 1e-5f);
    const float3 worldFar  = pFar.xyz / max(abs(pFar.w), 1e-5f);
    const float3 ro = worldNear;
    const float3 rd = normalize(worldFar - worldNear);

    const float3 bmin = u_BoundsMinAndDensity.xyz;
    const float3 bmax = u_BoundsMaxAndStep.xyz;
    const float densityScale = max(0.0f, u_BoundsMinAndDensity.w);
    float2 hit = IntersectAABB(ro, rd, bmin, bmax);

    // Reversed-Z opaque depth termination
    if (u_ViewportAndFlags.z > 0.5f) {
        const float sceneDepth = u_OpaqueDepth.SampleLevel(u_LinearClamp, uv, 0.0f);
        if (sceneDepth > 1e-5f) {
            const float4 pOpaque = mul(u_InvViewProj, float4(ndc, sceneDepth, 1.0f));
            const float3 worldOpaque = pOpaque.xyz / max(abs(pOpaque.w), 1e-5f);
            const float tOpaque = length(worldOpaque - ro);
            hit.y = min(hit.y, tOpaque);
        }
    }

    if (hit.y <= hit.x || densityScale <= 0.0f) {
        u_OutVolume[dtid.xy] = float4(0.0f, 0.0f, 0.0f, 1.0f);
        return;
    }

    const int steps = clamp((int)u_BoundsMaxAndStep.w, 8, 64);
    const float span = hit.y - hit.x;
    const float dt = span / (float)steps;
    const float jitter = InterleavedGradientNoise(float2(dtid.xy) + u_CameraPosAndTime.w * 7.13f);
    const float3 ext = max(bmax - bmin, float3(1e-3f, 1e-3f, 1e-3f));
    const float3 sunDir = normalize(u_SunDirAndShadow.xyz);
    const float shadowStrength = clamp(u_SunDirAndShadow.w, 0.0f, 1.0f);
    const float tempScale = max(800.0f, u_SunColorAndTempScale.w);
    const float bbIntensity = max(0.0f, u_FogColorAndIntensity.w);
    const float fogBlend = clamp(u_ViewportAndFlags.w, 0.0f, 1.0f);

    float transmittance = 1.0f;
    float3 radiance = float3(0.0f, 0.0f, 0.0f);
    const float3 albedo = float3(0.75f, 0.72f, 0.68f);

    for (int i = 0; i < steps; ++i) {
        if (transmittance < 0.01f) break;
        const float t = hit.x + ((float)i + jitter) * dt;
        const float3 wp = ro + rd * t;
        const float3 uvw = (wp - bmin) / ext;
        const float2 dtSample = u_VolumeGrid.SampleLevel(u_LinearClamp, uvw, 0.0f);
        const float density = dtSample.x * densityScale;
        if (density <= 0.002f) continue;

        const float temp = dtSample.y;
        const float stepT = exp(-density * dt);
        const float selfShadow = lerp(1.0f, SampleShadowTransmittance(wp, bmin, bmax, sunDir, densityScale), shadowStrength);
        const float3 scatter = albedo * (u_SunColorAndTempScale.xyz * selfShadow + float3(0.08f, 0.10f, 0.14f));
        const float3 emission = EvaluateBlackbodyRGB(temp * tempScale) * (temp * temp * bbIntensity);
        const float3 stepRad = lerp(scatter + emission, u_FogColorAndIntensity.xyz, fogBlend * 0.25f);

        radiance += transmittance * (1.0f - stepT) * stepRad;
        transmittance *= stepT;
    }

    u_OutVolume[dtid.xy] = float4(radiance, transmittance);
}

[numthreads(8, 8, 1)]
void CSVolumeComposite(uint3 dtid : SV_DispatchThreadID) {
    const uint2 res = uint2((uint)u_ViewportAndFlags.x, (uint)u_ViewportAndFlags.y);
    if (dtid.x >= res.x || dtid.y >= res.y) return;
    // Edge-aware stub pass sharing the exact 3/64 DWORD root layout for half->full upsampling.
    const float2 uv = (float2(dtid.xy) + 0.5f) / max(float2(res), float2(1.0f, 1.0f));
    const float centerD = u_OpaqueDepth.SampleLevel(u_LinearClamp, uv, 0.0f);
    const float2 sampleRG = u_VolumeGrid.SampleLevel(u_LinearClamp, float3(uv, 0.5f), 0.0f);
    const float weight = (centerD > 0.999f) ? 0.0f : 1.0f;
    u_OutVolume[dtid.xy] = float4(sampleRG.xxx * weight, 1.0f - clamp(sampleRG.x, 0.0f, 1.0f));
}
