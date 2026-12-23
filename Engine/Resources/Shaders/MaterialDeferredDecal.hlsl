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
// MaterialDeferredDecal.hlsl - Domain "DeferredDecal" Compute Shader Template
// Dual-compiled HLSL 2021 (DXIL 6.0 & SPIR-V 1.3) matching DecalProjectCompute.
// Executes full compute-eligible MaterialGraphs per tile-culled decal run,
// interleaved in exact SortPriority order with fast-path DecalProjectCS runs.
// =============================================================================

#include "KiteDepthCommon.hlsli"
#include "DecalCommon.hlsli"
#include "PBRCommon.hlsli"

cbuffer DecalPassConstantsCB : register(b0, space0) {
    DecalPassConstants u_DecalPass;
};

#if defined(__spirv__)
struct DecalRunPushConstants_t {
    uint4 Params; // x = RunStartIdx, y = RunEndIdx, z = ProgramSlot, w = Flags (bit0=IsFirstRun, bit1=HasEmissiveTarget, bits2..5=MatOutputMask)
};
[[vk::push_constant]] DecalRunPushConstants_t DecalRunPushConstants;
#define u_DecalRunRange (DecalRunPushConstants.Params)
#else
cbuffer DecalRunPushBuffer : register(b9, space0) {
    uint4 u_DecalRunRange;
};
#endif

// space2: DBuffer & Correspondence/Emissive outputs (u0..u4) + Stage 1 inputs (t5..t8)
#if defined(__spirv__)
[[vk::image_format("rgba16f")]]
#endif
RWTexture2D<float4> out_DecalDBufferBaseColor        : register(u0, space2);
#if defined(__spirv__)
[[vk::image_format("rgba16f")]]
#endif
RWTexture2D<float4> out_DecalDBufferNormal           : register(u1, space2);
#if defined(__spirv__)
[[vk::image_format("rgba8")]]
#endif
RWTexture2D<float4> out_DecalDBufferRoughMetalWeight : register(u2, space2);
#if defined(__spirv__)
[[vk::image_format("r32ui")]]
#endif
RWTexture2D<uint>   out_DecalCorrespondenceHash      : register(u3, space2);
#if defined(__spirv__)
[[vk::image_format("rgba16f")]]
#endif
RWTexture2D<float4> out_DecalDBufferEmissive         : register(u4, space2);

Texture2D<float>    g_SceneDepth                     : register(t5, space2);
Texture2D<float4>   g_Stage1GeomNormal               : register(t6, space2);
Texture2D<uint>     g_Stage1LayerMask                : register(t7, space2);
Texture2D<float4>   g_ReservedDecalInput             : register(t8, space2);

// space8: Culled view decals, tile lists, and per-decal fade metadata
StructuredBuffer<GPUDecalVolume> g_DecalVolumes      : register(t0, space8);
StructuredBuffer<uint>           g_TileDecalCounts   : register(t1, space8);
StructuredBuffer<uint>           g_TileDecalIndices  : register(t2, space8);
StructuredBuffer<float4>         g_DecalFadeParams   : register(t3, space8);

// space9: Generation-Safe Typed Bindless Material, ParamHeap & Texture Heap Tables
struct GPUBindlessMaterialRecord {
    float4 BaseColor;
    float4 SecondaryColor;
    float4 PBRParams;
    float4 UVAndCoat;
    float4 ExtraMaterial;
    float4 SheenAndSSS;
    uint4  TextureIndices0;
    uint4  TextureIndices1AndMeta;
};

struct GPUMaterialReliefRecord {
    float4 ReliefParams;
    uint4  HeightMapAndMeta;
};

#ifndef KITE_BINDLESS_CUBE_CAPACITY
#define KITE_BINDLESS_CUBE_CAPACITY 64
#endif
#ifndef KITE_BINDLESS_TEX2DARRAY_CAPACITY
#define KITE_BINDLESS_TEX2DARRAY_CAPACITY 64
#endif
#ifndef KITE_BINDLESS_TEX3D_CAPACITY
#define KITE_BINDLESS_TEX3D_CAPACITY 32
#endif

StructuredBuffer<GPUBindlessMaterialRecord> g_BindlessMaterials      : register(t0, space9);
ByteAddressBuffer                           g_MaterialGraphParamHeap : register(t1, space9);
StructuredBuffer<GPUMaterialReliefRecord>   g_MaterialReliefRecords  : register(t2, space9);
TextureCube                                 g_BindlessTexturesCube[KITE_BINDLESS_CUBE_CAPACITY]        : register(t16, space9);
Texture2DArray                              g_BindlessTextures2DArray[KITE_BINDLESS_TEX2DARRAY_CAPACITY] : register(t512, space9);
Texture3D                                   g_BindlessTextures3D[KITE_BINDLESS_TEX3D_CAPACITY]         : register(t1024, space9);
Texture2D                                   g_BindlessTextures2D[]   : register(t2048, space9);
SamplerState                                g_BindlessSamplers[]     : register(s2600, space9);

#include "MaterialCollectionBindless.hlsli"

#define KITE_RELIEF_ENABLE_BINDLESS_HELPERS 1
#include "SurfaceParallaxCommon.hlsli"
#include "SurfaceNormalCommon.hlsli"

// =============================================================================
// MaterialGraph Surface ABI & Graph Globals (Shared with VisMaterialGraphEvaluate)
// =============================================================================
struct MaterialSurface {
    float3 BaseColor;
    float Metallic;
    float Roughness;
    float3 Normal;
    float3 Emission;
    float AO;
    float Clearcoat;
    float ClearcoatRoughness;
    float Anisotropy;
    float AnisotropyRotation;
    float3 SheenColor;
    float SheenRoughness;
    float3 SubsurfaceColor;
    float SubsurfaceRadius;
    float3 AbsorptionColor;
    float IOR;
    float Dispersion;
    uint FeatureFlags;
    float Opacity;
    float RefractionStrength;
    float Thickness;
    float3 RefractionTint;
    uint SurfaceType;
    float Specular;
    float MicroShadowStrength;
    float SpecularAAStrength;
    float PixelDepthOffset;
    uint ShadingModelID;
    uint SubsurfaceProfileIndex;
    float3 IrisNormal;
    float IrisMask;
    float IrisDistance;
    float3 HairTangent;
    float HairScatter;
    float HairBacklit;
};

static float3 g_KiteGraphWorldNormal = float3(0.0, 1.0, 0.0);
static float3 g_KiteGraphWorldNormalDX = float3(0.0, 0.0, 0.0);
static float3 g_KiteGraphWorldNormalDY = float3(0.0, 0.0, 0.0);
static float4 g_KiteGraphWorldTangent = float4(1.0, 0.0, 0.0, 1.0);
static float3 g_KiteGraphViewDir = float3(0.0, 0.0, 1.0);
static float  g_KiteGraphTime = 0.0;
static float3 g_KiteGraphWorldPos = float3(0.0, 0.0, 0.0);
static float3 g_KiteGraphLocalPos = float3(0.0, 0.0, 0.0);
static float3 g_KiteGraphLocalPosDX = float3(0.0, 0.0, 0.0);
static float3 g_KiteGraphLocalPosDY = float3(0.0, 0.0, 0.0);
static float3 g_KiteGraphWorldPosDX = float3(0.0, 0.0, 0.0);
static float3 g_KiteGraphWorldPosDY = float3(0.0, 0.0, 0.0);
static float4 g_KiteGraphVertexColor = float4(1.0, 1.0, 1.0, 1.0);
static float4 g_KiteGraphVertexColorDX = float4(0.0, 0.0, 0.0, 0.0);
static float4 g_KiteGraphVertexColorDY = float4(0.0, 0.0, 0.0, 0.0);
static float2 g_KiteGraphUV1 = float2(0.0, 0.0);
static float2 g_KiteGraphUV1DX = float2(0.0, 0.0);
static float2 g_KiteGraphUV1DY = float2(0.0, 0.0);
#ifndef KITE_GRAPH_UV23_DEFINED
#define KITE_GRAPH_UV23_DEFINED 1
static float2 g_KiteGraphUV2 = float2(0.0, 0.0);
static float2 g_KiteGraphUV2DX = float2(0.0, 0.0);
static float2 g_KiteGraphUV2DY = float2(0.0, 0.0);
static float2 g_KiteGraphUV3 = float2(0.0, 0.0);
static float2 g_KiteGraphUV3DX = float2(0.0, 0.0);
static float2 g_KiteGraphUV3DY = float2(0.0, 0.0);
#endif
static float3 g_KiteGraphCameraPos = float3(0.0, 0.0, 0.0);
static float3 g_KiteGraphObjectPos = float3(0.0, 0.0, 0.0);
static float4 g_KiteGraphObjectBounds = float4(0.5, 0.5, 0.5, 0.8660254);
static float  g_KiteGraphInstanceRandom = 0.0;
static float4 g_KiteGraphGroundColorTint = float4(1.0, 1.0, 1.0, 1.0);
static float4 g_KiteGraphScreenPos = float4(0.0, 0.0, 0.0, 0.0);
static float4 g_KiteGraphScreenPosDX = float4(0.0, 0.0, 0.0, 0.0);
static float4 g_KiteGraphScreenPosDY = float4(0.0, 0.0, 0.0, 0.0);
static float  g_KiteGraphSceneDepth = 0.0;
static float  g_KiteGraphPixelDepth = 0.0;
static float  g_KiteGraphPixelDepthDX = 0.0;
static float  g_KiteGraphPixelDepthDY = float2(0.0, 0.0).x;
static float  g_KiteGraphIsFrontFace = 1.0;
static float3 g_KiteGraphSunDir = float3(0.45, 0.85, 0.25);

float4 KiteGetInstanceCustomData(uint vecIdx) {
    return float4(0.0, 0.0, 0.0, 0.0);
}

float KiteHashInstanceRandom(uint2 identityXY) {
    uint h = identityXY.x * 0x9E3779B1u ^ identityXY.y * 0x85EBCA77u + 0xC2B2AE3Du;
    h ^= h >> 16u;
    h *= 0x7FEB352Du;
    h ^= h >> 15u;
    return float(h & 0x00FFFFFFu) / 16777216.0;
}

#ifndef KITE_SAFE_NORMAL_DEFINED
#define KITE_SAFE_NORMAL_DEFINED 1
float3 KiteSafeNormal(float3 value, float3 fallback) {
    return dot(value, value) > 1e-12 ? normalize(value) : fallback;
}
#endif

// @KITE_GRAPH_DECLARATIONS@

// @KITE_GRAPH_FUNCTION@

float3 SafeNormalizeDecalVec(float3 v, float3 fallbackN) {
    float lenSq = dot(v, v);
    return (lenSq > 1e-12 && all(isfinite(v))) ? (v * rsqrt(lenSq)) : fallbackN;
}

uint HashDecalUint(uint x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

uint HashQuantizedFloat4(float4 v) {
    float4 c = clamp(v, -16384.0, 16384.0) * 1024.0;
    int4 q = int4(floor(c + 0.5));
    uint h = asuint(q.x);
    h = HashDecalUint(h ^ asuint(q.y));
    h = HashDecalUint(h ^ asuint(q.z));
    h = HashDecalUint(h ^ asuint(q.w));
    return h;
}

float3 UnprojectDecalWorld(float ndcX, float ndcY, float depthZ) {
    float4 clipH = mul(u_DecalPass.InvViewProjection, float4(ndcX, ndcY, depthZ, 1.0));
    float invW = (abs(clipH.w) > 1e-6) ? (1.0 / clipH.w) : 1.0;
    return clipH.xyz * invW;
}

float3 ComputeAnalyticPlanePixelDelta(
    float  ndcXStep,
    float  ndcYStep,
    float  depth,
    float  zProbe,
    float3 worldPos,
    float3 geomNormal) {
    float3 rA = UnprojectDecalWorld(ndcXStep, ndcYStep, depth);
    float3 rB = UnprojectDecalWorld(ndcXStep, ndcYStep, zProbe);
    float3 perpDelta = rA - worldPos;
    float  perpLen = length(perpDelta);
    float3 rayDir = rB - rA;
    float  rayLen = length(rayDir);
    if (rayLen <= 1e-6) {
        return perpDelta;
    }
    float denom = dot(rayDir, geomNormal);
    if (abs(denom) <= 1e-4 * rayLen) {
        return perpDelta;
    }
    float3 planeDelta = (rA + rayDir * (dot(worldPos - rA, geomNormal) / denom)) - worldPos;
    float maxLen = max(perpLen * 8.0, 1e-4);
    float planeLen = length(planeDelta);
    return (planeLen > maxLen) ? (planeDelta * (maxLen / planeLen)) : planeDelta;
}

groupshared uint gs_RunHasDecal;

[numthreads(16, 16, 1)]
void CSMain(uint3 dtid : SV_DispatchThreadID, uint3 groupId : SV_GroupID, uint groupIndex : SV_GroupIndex) {
    uint width = max(uint(u_DecalPass.ViewportAndTileParams.x + 0.5), 1u);
    uint height = max(uint(u_DecalPass.ViewportAndTileParams.y + 0.5), 1u);

    uint tileCountX = max(u_DecalPass.TileGridAndCounts.x, 1u);
    uint tileIdx = groupId.y * tileCountX + groupId.x;
    uint tileCount = min(g_TileDecalCounts[tileIdx], KITE_MAX_DECALS_PER_TILE);
    uint activeDecalCount = min(u_DecalPass.TileGridAndCounts.z, KITE_MAX_DECALS_PER_VIEW);

    uint runStart = u_DecalRunRange.x;
    uint runEnd = u_DecalRunRange.y;
    uint programSlot = u_DecalRunRange.z;
    bool isFirstRun = (u_DecalRunRange.w & 1u) != 0u;
    bool hasEmissiveTarget = (u_DecalRunRange.w & 2u) != 0u;
    uint matOutputMask = (u_DecalRunRange.w >> 2u) & 0xFu;

    if (!isFirstRun) {
        if (groupIndex == 0u) {
            uint found = 0u;
            uint tileBaseCheck = tileIdx * KITE_MAX_DECALS_PER_TILE;
            for (uint tiCheck = 0u; tiCheck < tileCount; ++tiCheck) {
                uint dIdxCheck = g_TileDecalIndices[tileBaseCheck + tiCheck];
                if (dIdxCheck < activeDecalCount && dIdxCheck >= runStart && dIdxCheck <= runEnd &&
                    g_DecalVolumes[dIdxCheck].TextureHandlesAndFlags.z == programSlot) {
                    found = 1u;
                    break;
                }
            }
            gs_RunHasDecal = found;
        }
        GroupMemoryBarrierWithGroupSync();
        if (gs_RunHasDecal == 0u) {
            return;
        }
    }

    if (dtid.x >= width || dtid.y >= height) {
        return;
    }

    int2 px = int2(dtid.xy);
    uint receiverMask = g_Stage1LayerMask.Load(int3(px, 0));
    float depth = g_SceneDepth.Load(int3(px, 0));
    float4 geomSample = g_Stage1GeomNormal.Load(int3(px, 0));
    if (receiverMask == 0u || !KiteIsValidSceneDepth(depth) ||
        geomSample.w <= 1e-4 || tileCount == 0u) {
        if (isFirstRun) {
            out_DecalDBufferBaseColor[px] = float4(0.0, 0.0, 0.0, 0.0);
            out_DecalDBufferNormal[px] = float4(0.0, 0.0, 0.0, 0.0);
            out_DecalDBufferRoughMetalWeight[px] = float4(0.0, 0.0, 0.0, 0.0);
            out_DecalCorrespondenceHash[px] = 0u;
            if (hasEmissiveTarget) {
                out_DecalDBufferEmissive[px] = float4(0.0, 0.0, 0.0, 0.0);
            }
        }
        return;
    }

    float3 geomN = SafeNormalizeDecalVec(geomSample.xyz, float3(0.0, 1.0, 0.0));
    bool isSkeletalReceiver = (geomSample.w > 1.5);
    float rcpW = u_DecalPass.ViewportAndTileParams.z;
    float rcpH = u_DecalPass.ViewportAndTileParams.w;
    float2 pxCenter = float2(dtid.xy) + 0.5;
    float ndcX = (pxCenter.x * rcpW) * 2.0 - 1.0;
    float ndcY = 1.0 - (pxCenter.y * rcpH) * 2.0;

    float3 worldPos = UnprojectDecalWorld(ndcX, ndcY, depth);
    float zProbe = clamp(depth + ((depth < 0.5) ? 0.05 : -0.05), 1e-5, 1.0);

    float3 dPdx = ComputeAnalyticPlanePixelDelta(ndcX + 2.0 * rcpW, ndcY, depth, zProbe, worldPos, geomN);
    float3 dPdy = ComputeAnalyticPlanePixelDelta(ndcX, ndcY - 2.0 * rcpH, depth, zProbe, worldPos, geomN);
    float2 unjitDeltaPx = float2(
        -u_DecalPass.Reserved0.x * float(width),
        u_DecalPass.Reserved0.y * float(height));
    float3 corrWorldPos = worldPos + dPdx * unjitDeltaPx.x + dPdy * unjitDeltaPx.y;

    float3 accumColor = float3(0.0, 0.0, 0.0);
    float  accumAlbedoA = 0.0;
    float3 accumNormal = float3(0.0, 0.0, 0.0);
    float  accumNormalA = 0.0;
    float  accumReplaceNumerator = 0.0;
    float  accumRough = 0.0;
    float  accumRoughA = 0.0;
    float  accumMetal = 0.0;
    float  accumMetalA = 0.0;
    float3 accumEmissive = float3(0.0, 0.0, 0.0);
    uint   correspondenceHash = 0u;

    if (!isFirstRun) {
        float4 prevBase = out_DecalDBufferBaseColor[px];
        accumColor = prevBase.rgb;
        accumAlbedoA = prevBase.a;

        float4 prevNrm = out_DecalDBufferNormal[px];
        accumNormalA = prevNrm.a;
        if (accumNormalA > 1e-5) {
            accumNormal = KiteOctDecodeNormal(prevNrm.xy) * accumNormalA;
            accumReplaceNumerator = prevNrm.b * accumNormalA;
        }

        float4 prevRM = out_DecalDBufferRoughMetalWeight[px];
        accumRough = prevRM.r;
        accumRoughA = prevRM.g;
        accumMetal = prevRM.b;
        accumMetalA = prevRM.a;
        correspondenceHash = out_DecalCorrespondenceHash[px];
        if (hasEmissiveTarget) {
            accumEmissive = out_DecalDBufferEmissive[px].rgb;
        }
    }

    float linSceneDepth = KiteLinearizeSceneDepthFromNearFar(
        depth,
        u_DecalPass.Reserved1.z,
        u_DecalPass.Reserved1.w,
        u_DecalPass.Reserved1.y > 0.5);

    uint tileBase = tileIdx * KITE_MAX_DECALS_PER_TILE;
    bool anyWrittenThisRun = false;

    [loop]
    for (uint ti = 0u; ti < tileCount; ++ti) {
        uint decalIdx = g_TileDecalIndices[tileBase + ti];
        if (decalIdx >= activeDecalCount || decalIdx < runStart || decalIdx > runEnd) {
            continue;
        }
        GPUDecalVolume d = g_DecalVolumes[decalIdx];
        if (d.TextureHandlesAndFlags.z != programSlot) {
            continue;
        }
        if ((receiverMask & d.MaskAndCorrespondence.x) == 0u) {
            continue;
        }
        if ((isSkeletalReceiver && !KiteDecalAffectsSkeletal(d)) ||
            (!isSkeletalReceiver && !KiteDecalAffectsStatic(d))) {
            continue;
        }

        float3 localPos = KiteTransformWorldToDecalLocal(d, worldPos);
        if (any(abs(localPos) > 0.5)) {
            continue;
        }

        float4 fadeP = g_DecalFadeParams[decalIdx];
        float3 projAxisWS = SafeNormalizeDecalVec(-d.WorldToLocalRow2.xyz, geomN);
        float cosTheta = abs(dot(geomN, projAxisWS));
        float angleLo = min(fadeP.x, fadeP.y);
        float angleHi = max(fadeP.x, fadeP.y);
        float angleFade = (angleHi - angleLo > 1e-5)
            ? smoothstep(angleLo, angleHi, cosTheta)
            : ((angleHi > 1e-5) ? step(angleHi, cosTheta) : 1.0);

        float distFade = 1.0;
        if (fadeP.z > 0.0) {
            float camDist = length(worldPos - u_DecalPass.CameraPosAndFade.xyz);
            if (fadeP.w > 1e-5) {
                distFade = 1.0 - smoothstep(fadeP.z, fadeP.z + fadeP.w, camDist);
            } else {
                distFade = (camDist <= fadeP.z) ? 1.0 : 0.0;
            }
        }

        float masterFade = saturate(angleFade * distFade * d.AlbedoTintAndOpacity.w);
        if (masterFade <= 1e-5) {
            continue;
        }

        float3 decT = SafeNormalizeDecalVec(d.WorldToLocalRow0.xyz, float3(1.0, 0.0, 0.0));
        float3 decB = SafeNormalizeDecalVec(d.WorldToLocalRow1.xyz, float3(0.0, 1.0, 0.0));
        float3 T = decT - geomN * dot(decT, geomN);
        if (dot(T, T) > 1e-6) {
            T = normalize(T);
        } else {
            float3 altB = decB - geomN * dot(decB, geomN);
            if (dot(altB, altB) > 1e-6) {
                T = normalize(cross(altB, geomN));
            } else {
                float3 up = (abs(geomN.y) < 0.999) ? float3(0.0, 1.0, 0.0) : float3(1.0, 0.0, 0.0);
                T = normalize(cross(up, geomN));
            }
        }
        float3 B = SafeNormalizeDecalVec(cross(geomN, T), decB);
        if (dot(B, decB) < 0.0) {
            B = -B;
        }

        float2 uv = (localPos.xy + 0.5) * d.UVScaleOffset.xy + d.UVScaleOffset.zw;
        float2 duvdx = float2(
            dot(d.WorldToLocalRow0.xyz, dPdx) * d.UVScaleOffset.x,
            dot(d.WorldToLocalRow1.xyz, dPdx) * d.UVScaleOffset.y);
        float2 duvdy = float2(
            dot(d.WorldToLocalRow0.xyz, dPdy) * d.UVScaleOffset.x,
            dot(d.WorldToLocalRow1.xyz, dPdy) * d.UVScaleOffset.y);

        g_KiteGraphWorldNormal = geomN;
        g_KiteGraphWorldTangent = float4(T, 1.0);
        g_KiteGraphViewDir = SafeNormalizeDecalVec(u_DecalPass.CameraPosAndFade.xyz - worldPos, float3(0.0, 0.0, 1.0));
        g_KiteGraphTime = u_DecalPass.Reserved1.x;
        g_KiteGraphWorldPos = worldPos;
        g_KiteGraphWorldPosDX = dPdx;
        g_KiteGraphWorldPosDY = dPdy;
        g_KiteGraphLocalPos = localPos;
        g_KiteGraphLocalPosDX = float3(
            dot(d.WorldToLocalRow0.xyz, dPdx),
            dot(d.WorldToLocalRow1.xyz, dPdx),
            dot(d.WorldToLocalRow2.xyz, dPdx));
        g_KiteGraphLocalPosDY = float3(
            dot(d.WorldToLocalRow0.xyz, dPdy),
            dot(d.WorldToLocalRow1.xyz, dPdy),
            dot(d.WorldToLocalRow2.xyz, dPdy));
        g_KiteGraphUV1 = uv;
        g_KiteGraphUV1DX = duvdx;
        g_KiteGraphUV1DY = duvdy;
        g_KiteGraphCameraPos = u_DecalPass.CameraPosAndFade.xyz;
        g_KiteGraphObjectPos = d.BoundsSphere.xyz;
        g_KiteGraphObjectBounds = float4(0.5, 0.5, 0.5, max(d.BoundsSphere.w, 0.01));
        g_KiteGraphInstanceRandom = KiteHashInstanceRandom(uint2(d.MaskAndCorrespondence.w, d.MaskAndCorrespondence.y));
        g_KiteGraphScreenPos = float4(pxCenter * float2(rcpW, rcpH), pxCenter);
        g_KiteGraphScreenPosDX = float4(rcpW, 0.0, 1.0, 0.0);
        g_KiteGraphScreenPosDY = float4(0.0, rcpH, 0.0, 1.0);
        g_KiteGraphSceneDepth = linSceneDepth;
        g_KiteGraphPixelDepth = linSceneDepth;
        g_KiteGraphIsFrontFace = 1.0;

        MaterialSurface surf = KiteEvaluateMaterialCompute(uv, duvdx, duvdy, d.MaskAndCorrespondence.z);
        float alpha = saturate(surf.Opacity * masterFade);
        if (alpha <= 1e-4) {
            continue;
        }

        uint chMask = KiteDecalChannelMask(d);
        bool writeEmissive = hasEmissiveTarget && ((matOutputMask & 8u) != 0u);
        if (chMask == KITE_DECAL_CHANNEL_NONE && !writeEmissive) {
            continue;
        }

        anyWrittenThisRun = true;

        if ((chMask & KITE_DECAL_CHANNEL_BASE_COLOR) != 0u) {
            float3 decalColor = max(surf.BaseColor * d.AlbedoTintAndOpacity.rgb, 0.0);
            accumColor = decalColor * alpha + accumColor * (1.0 - alpha);
            accumAlbedoA = alpha + accumAlbedoA * (1.0 - alpha);
        }

        if ((chMask & KITE_DECAL_CHANNEL_ROUGHNESS) != 0u) {
            float roughVal = KiteDecalOverridesRoughness(d)
                ? clamp(d.MaterialAndFadeParams.x, 0.04, 1.0)
                : clamp(surf.Roughness, 0.04, 1.0);
            accumRough = roughVal * alpha + accumRough * (1.0 - alpha);
            accumRoughA = alpha + accumRoughA * (1.0 - alpha);
        }

        if ((chMask & KITE_DECAL_CHANNEL_METALLIC) != 0u) {
            float metalVal = KiteDecalOverridesMetallic(d)
                ? saturate(d.MaterialAndFadeParams.y)
                : saturate(surf.Metallic);
            accumMetal = metalVal * alpha + accumMetal * (1.0 - alpha);
            accumMetalA = alpha + accumMetalA * (1.0 - alpha);
        }

        float effNormalStrength = max(d.MaterialAndFadeParams.z, 0.0);
        if ((chMask & KITE_DECAL_CHANNEL_NORMAL) != 0u && effNormalStrength > 1e-4) {
            float3 tsN = surf.Normal;
            tsN.xy *= effNormalStrength;
            tsN = SafeNormalizeDecalVec(tsN, float3(0.0, 0.0, 1.0));
            float3 decNrmWS = SafeNormalizeDecalVec(T * tsN.x + B * tsN.y + geomN * tsN.z, geomN);

            accumNormal = decNrmWS * alpha + accumNormal * (1.0 - alpha);
            accumNormalA = alpha + accumNormalA * (1.0 - alpha);
            float isLin = (KiteDecalNormalBlendMode(d) == KITE_DECAL_NORMAL_BLEND_LINEAR) ? 1.0 : 0.0;
            accumReplaceNumerator = isLin * alpha + accumReplaceNumerator * (1.0 - alpha);
        }

        if (hasEmissiveTarget) {
            if ((chMask & KITE_DECAL_CHANNEL_BASE_COLOR) != 0u) {
                accumEmissive *= (1.0 - alpha);
            }
            if (writeEmissive) {
                accumEmissive += max(surf.Emission, 0.0) * alpha;
            }
        }

        float3 corrLocalPos = KiteTransformWorldToDecalLocal(d, corrWorldPos);
        uint2 qUV = uint2(clamp(floor((corrLocalPos.xy + 0.5) * 64.0), 0.0, 64.0));
        uint matGen = max(d.TextureHandlesAndFlags.y, 1u);
        uint w2lHash = HashQuantizedFloat4(d.WorldToLocalRow0);
        w2lHash = HashDecalUint(w2lHash ^ HashQuantizedFloat4(d.WorldToLocalRow1));
        w2lHash = HashDecalUint(w2lHash ^ HashQuantizedFloat4(d.WorldToLocalRow2));
        w2lHash = HashDecalUint(w2lHash ^ HashQuantizedFloat4(d.WorldToLocalRow3));
        uint layerSeed = HashDecalUint(
            d.MaskAndCorrespondence.y ^
            (matGen * 0x9E3779B9u) ^
            w2lHash ^
            d.TextureHandlesAndFlags.w ^
            ((qUV.x + 1u) * 73856093u) ^
            ((qUV.y + 1u) * 19349663u));
        correspondenceHash = HashDecalUint(correspondenceHash ^ layerSeed);
        if (correspondenceHash == 0u) {
            correspondenceHash = 1u;
        }
    }

    if (isFirstRun || anyWrittenThisRun) {
        out_DecalDBufferBaseColor[px] = float4(accumColor, saturate(accumAlbedoA));
        float replaceWeight = (accumNormalA > 1e-4) ? saturate(accumReplaceNumerator / accumNormalA) : 0.0;
        if (accumNormalA > 1e-4 && dot(accumNormal, accumNormal) > 1e-8) {
            out_DecalDBufferNormal[px] = float4(KiteOctEncodeNormal(normalize(accumNormal)), replaceWeight, saturate(accumNormalA));
        } else {
            out_DecalDBufferNormal[px] = float4(0.0, 0.0, 0.0, 0.0);
        }
        out_DecalDBufferRoughMetalWeight[px] = float4(
            saturate(accumRough),
            saturate(accumRoughA),
            saturate(accumMetal),
            saturate(accumMetalA));
        out_DecalCorrespondenceHash[px] = correspondenceHash;
        if (hasEmissiveTarget) {
            out_DecalDBufferEmissive[px] = float4(max(accumEmissive, 0.0), 0.0);
        }
    }
}
