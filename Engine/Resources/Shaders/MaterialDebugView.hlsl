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

// KiteEngine MaterialDebugViewMode Resolve Compute Shader (M53 S26)
// Supports all 14 non-Lit modes across D3D12 & Vulkan with zero mid-frame AsyncCompute.

#include "VisGBufferCommon.hlsli"

cbuffer MaterialDebugViewCB : register(b0, space0) {
    uint4  g_Params0;      // x=Mode, y=Width, z=Height, w=Flags (1=HasDebugGBuf, 2=HasCustomDepth, 4=HasQuadOverdraw, 8=HasHDR)
    float4 g_SunDirAndMax; // xyz=SunDir (towards sun), w=MaxComplexityInstructions
    float4 g_NearFarMisc;  // x=Near, y=Far, z=HasVisGBuffer, w=0
};

Texture2D<float4> g_HDRColor     : register(t0, space1);
Texture2D<float4> g_GBuffer0     : register(t1, space1);
Texture2D<float4> g_GBuffer1     : register(t2, space1);
Texture2D<float4> g_GBuffer2     : register(t3, space1);
Texture2D<uint2>  g_MaterialMeta : register(t4, space1);
Texture2D<uint>   g_QuadOverdraw : register(t5, space1);
Texture2D<float>  g_CustomDepth  : register(t6, space1);
Texture2D<uint>   g_CustomStencil: register(t7, space1);

RWTexture2D<float4> out_DebugColor : register(u0, space2);

static const uint kComplexityUnavailableSentinel = 0xFFFFFFFFu;

float3 HashColor(uint id) {
    uint h = id * 747796405u + 2891336453u;
    h = ((h >> ((h >> 28u) + 4u)) ^ h) * 277803737u;
    h = (h >> 22u) ^ h;
    float r = float((h >>  0u) & 0xFFu) / 255.0;
    float g = float((h >>  8u) & 0xFFu) / 255.0;
    float b = float((h >> 16u) & 0xFFu) / 255.0;
    return saturate(float3(r, g, b) * 0.8 + 0.15);
}

float3 ShadingModelColor(uint modelId) {
    switch (modelId) {
        case 0u: return float3(0.05, 0.05, 0.08); // Empty/Unlit
        case 1u: return float3(0.25, 0.72, 0.95); // StandardPBR / DefaultLit
        case 2u: return float3(0.95, 0.65, 0.20); // ClearCoat / Aniso
        case 3u: return float3(0.85, 0.35, 0.85); // Sheen / Cloth
        case 4u: return float3(0.28, 0.85, 0.35); // TwoSidedFoliage
        case 5u: return float3(0.95, 0.90, 0.30); // ExtendedPBR
        case 6u: return float3(0.95, 0.42, 0.38); // SubsurfaceProfile
        case 7u: return float3(0.20, 0.95, 0.88); // Eye
        case 8u: return float3(0.72, 0.45, 0.22); // Hair
        case 9u: return float3(0.15, 0.45, 0.98); // SingleLayerWater
        case 10u: return float3(0.55, 0.95, 0.68); // ThinTranslucent
        default: return HashColor(modelId + 17u);
    }
}

float3 ComplexityRamp(float t) {
    t = saturate(t);
    if (t < 0.333) {
        return lerp(float3(0.04, 0.75, 0.18), float3(0.95, 0.92, 0.10), t / 0.333);
    }
    if (t < 0.666) {
        return lerp(float3(0.95, 0.92, 0.10), float3(0.95, 0.16, 0.08), (t - 0.333) / 0.333);
    }
    return lerp(float3(0.95, 0.16, 0.08), float3(1.0, 1.0, 1.0), (t - 0.666) / 0.334);
}

float3 QuadOverdrawColor(uint sampleCount) {
    // Each 2x2 quad has up to 4 pixel invocations per single layer pass.
    if (sampleCount == 0u) return float3(0.02, 0.03, 0.08);
    if (sampleCount <= 4u) return float3(0.10, 0.45, 0.95);   // 1x layer
    if (sampleCount <= 8u) return float3(0.12, 0.85, 0.32);   // 2x overdraw
    if (sampleCount <= 16u) return float3(0.95, 0.85, 0.12);  // 3-4x overdraw
    return float3(0.98, 0.12, 0.08);                          // 5x+ overdraw
}

[numthreads(8, 8, 1)]
void CSMain(uint3 dtid : SV_DispatchThreadID) {
    const uint width = g_Params0.y;
    const uint height = g_Params0.z;
    if (dtid.x >= width || dtid.y >= height) return;

    const int2 px = int2(dtid.xy);
    const uint mode = g_Params0.x;
    const uint flags = g_Params0.w;
    const bool hasCustomDepth = (flags & 2u) != 0u;
    const bool hasQuadOverdraw = (flags & 4u) != 0u;
    const bool hasHDR = (flags & 8u) != 0u;

    const float4 hdr = hasHDR ? g_HDRColor.Load(int3(px, 0)) : float4(0.0, 0.0, 0.0, 1.0);
    const float4 gb0 = g_GBuffer0.Load(int3(px, 0));
    const float4 gb1 = g_GBuffer1.Load(int3(px, 0));
    const float4 gb2 = g_GBuffer2.Load(int3(px, 0));
    const uint2 meta = g_MaterialMeta.Load(int3(px, 0));

    uint modelId = 0u;
    uint gbufFlags = 0u;
    KiteUnpackGBufferShadingMeta(gb2.a, modelId, gbufFlags);
    const bool validSurface = (meta.x != 0u) || (modelId != 0u);
    const float3 N = validSurface ? KiteOctDecodeNormal(gb1.rg) : float3(0.0, 1.0, 0.0);
    const float3 sunDir = normalize(g_SunDirAndMax.xyz);
    const float ndotl = saturate(dot(N, sunDir));
    const float rough = gb1.b;
    const float metal = gb1.a;
    const float ao = gb0.a;
    const float3 baseColor = gb0.rgb;

    float3 outColor = hdr.rgb;

    switch (mode) {
        case 1u: // BaseColor
            outColor = validSurface ? baseColor : float3(0.02, 0.02, 0.03);
            break;
        case 2u: { // LightingOnly
            if (validSurface) {
                float3 albedoSafe = max(baseColor, float3(0.04, 0.04, 0.04));
                outColor = hasHDR ? clamp(hdr.rgb / albedoSafe * 0.5, 0.0, 4.0) : (ndotl * 0.8 + 0.2).xxx;
            } else {
                outColor = float3(0.02, 0.02, 0.03);
            }
            break;
        }
        case 3u: { // DetailLighting
            if (validSurface) {
                float direct = ndotl * 0.85;
                float hemi = (N.y * 0.5 + 0.5) * 0.25 + 0.08;
                float spec = pow(saturate(dot(N, normalize(sunDir + float3(0.0, 0.0, 1.0)))), lerp(64.0, 4.0, rough)) * 0.35;
                outColor = (0.5 * (direct + hemi) * ao + spec).xxx;
            } else {
                outColor = float3(0.02, 0.02, 0.03);
            }
            break;
        }
        case 4u: // WorldNormal
            outColor = validSurface ? saturate(N * 0.5 + 0.5) : float3(0.02, 0.02, 0.03);
            break;
        case 5u: // Roughness
            outColor = validSurface ? rough.xxx : float3(0.02, 0.02, 0.03);
            break;
        case 6u: // Metallic
            outColor = validSurface ? metal.xxx : float3(0.02, 0.02, 0.03);
            break;
        case 7u: // Specular (F0)
            outColor = validSurface ? lerp(float3(0.04, 0.04, 0.04), baseColor, metal) : float3(0.02, 0.02, 0.03);
            break;
        case 8u: // AO
            outColor = validSurface ? ao.xxx : float3(0.02, 0.02, 0.03);
            break;
        case 9u: // ShadingModel
            outColor = validSurface ? ShadingModelColor(modelId) : float3(0.02, 0.02, 0.03);
            break;
        case 10u: // MaterialID
            outColor = (meta.x != 0u) ? HashColor(meta.x) : float3(0.02, 0.02, 0.03);
            break;
        case 11u: { // ShaderComplexity
            if (!validSurface) {
                outColor = float3(0.02, 0.02, 0.03);
            } else if (meta.y == kComplexityUnavailableSentinel) {
                // Unmistakable magenta checkerboard for unavailable counts (NEVER zero/green).
                uint checker = ((dtid.x >> 3) + (dtid.y >> 3)) & 1u;
                outColor = checker != 0u ? float3(0.92, 0.05, 0.88) : float3(0.22, 0.02, 0.24);
            } else {
                float maxInstr = max(g_SunDirAndMax.w, 64.0);
                outColor = ComplexityRamp(float(meta.y) / maxInstr);
            }
            break;
        }
        case 12u: { // QuadOverdraw (Forward only)
            if (hasQuadOverdraw) {
                uint q = g_QuadOverdraw.Load(int3(px >> 1, 0));
                outColor = QuadOverdrawColor(q);
            } else {
                outColor = float3(0.02, 0.03, 0.08);
            }
            break;
        }
        case 13u: { // CustomDepth
            if (hasCustomDepth) {
                float d = g_CustomDepth.Load(int3(px, 0));
                // Reversed-Z: 0 is far/background, >0 is tagged geometry
                float vis = (d > 1e-6) ? saturate(pow(d, 0.25) * 1.1) : 0.0;
                outColor = (d > 1e-6) ? float3(vis * 0.25, vis * 0.90, vis) : float3(0.0, 0.0, 0.0);
            } else {
                outColor = float3(0.0, 0.0, 0.0);
            }
            break;
        }
        case 14u: { // CustomStencil
            if (hasCustomDepth) {
                uint st = g_CustomStencil.Load(int3(px, 0));
                outColor = (st > 0u) ? HashColor(st * 131u + 7u) : float3(0.0, 0.0, 0.0);
            } else {
                outColor = float3(0.0, 0.0, 0.0);
            }
            break;
        }
        default:
            outColor = hdr.rgb;
            break;
    }

    out_DebugColor[dtid.xy] = float4(outColor, 1.0);
}

#ifdef KITE_MAT_DEBUG_CLEAR_QUAD
RWTexture2D<uint> out_QuadOverdrawClear : register(u0, space1);

[numthreads(8, 8, 1)]
void CSClearQuadOverdraw(uint3 dtid : SV_DispatchThreadID) {
    uint w = 0u, h = 0u;
    out_QuadOverdrawClear.GetDimensions(w, h);
    if (dtid.x < w && dtid.y < h) {
        out_QuadOverdrawClear[dtid.xy] = 0u;
    }
}
#endif
