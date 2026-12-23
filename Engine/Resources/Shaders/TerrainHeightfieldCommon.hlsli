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

#ifndef KITE_TERRAIN_HEIGHTFIELD_COMMON_HLSLI
#define KITE_TERRAIN_HEIGHTFIELD_COMMON_HLSLI

#include "VisGBufferCommon.hlsli"

// High-bit sentinel VisID distinguishing GPU heightfield terrain from mesh/cluster DrawRecords (<= 0x03FFFFFFu).
#define KITE_VIS_TERRAIN_CLIPMAP_TAG        0x80000000u

#define KITE_TERRAIN_CLIPMAP_FLAG_R32_FLOAT (1u << 0u)
#define KITE_TERRAIN_CLIPMAP_FLAG_HAS_HOLES (1u << 1u)
#define KITE_TERRAIN_CLIPMAP_FLAG_HAS_DEFORM (1u << 2u)
#define KITE_TERRAIN_CLIPMAP_FLAG_HAS_SPLAT (1u << 3u)
#define KITE_TERRAIN_CLIPMAP_FLAG_HAS_ALBEDO_ARR (1u << 4u)
#define KITE_TERRAIN_CLIPMAP_FLAG_HAS_NORMAL_ARR (1u << 5u)
#define KITE_TERRAIN_CLIPMAP_FLAG_HAS_ORM_ARR    (1u << 6u)
#define KITE_TERRAIN_CLIPMAP_FLAG_HAS_SPLAT1     (1u << 7u)
#define KITE_TERRAIN_CLIPMAP_FLAG_HAS_WETNESS    (1u << 8u)

struct TerrainClipmapConstants {
    float4x4 ViewProj;
    float4x4 PrevViewProj;
    float4x4 UnjitteredViewProj;
    float4x4 PrevUnjitteredViewProj;
    float4x4 InvViewProj;

    // xy = Atlas world origin XZ relative to ViewOriginD; zw = 1 / WorldSpanXZ
    float4 AtlasOriginAndInvSpanXZ;
    // xy = WorldSpanXZ; zw = AtlasTexelSize (1/W, 1/H)
    float4 AtlasSpanAndTexelXZ;
    // x = TerrainOriginRelY, y = MinHeightMeters, z = MaxHeightMeters, w = SampleSpacingMeters
    float4 HeightAndSpacing;
    // x = DeformGridOriginRelX, y = DeformGridOriginRelZ, z = 1/DeformSpan, w = DeformTexelInv
    float4 DeformOriginAndInvSpan;
    // xyz = CameraPosRel, w = BaseCellMeters
    float4 CameraPosAndBaseCell;
    // xyz = SunDir, w = SunIntensity
    float4 SunDirAndIntensity;
    // xyz = SunColor, w = AmbientIntensity
    float4 SunColorAndAmbient;
    // x = GeomorphStartRatio, y = GeomorphEndRatio, z = TessMaxFactor, w = ScreenWidth
    float4 GeomorphAndScreen;
    // x = Flags, y = RingCount, z = LayerCount, w = DebugViewMode
    uint4  FlagsAndCounts;
    // x = ScreenWidth, y = ScreenHeight, z = InvWidth, w = InvHeight
    float4 ViewportSize;
    // xyz = PrevOriginDeltaRel (prevViewOriginD - viewOriginD + atlasShift), w = WetnessWaterY
    float4 PrevOriginShiftAndWaterY;
    // x = ShorelineWetnessBand, y = ContentRevisionLow, z = ClipmapSlot, w = WriteReceiverFlag
    float4 WetnessAndMeta;
    // xyzw = per-layer UV tiling scale for layers 0..3 and 4..7
    float4 LayerTiling0;
    float4 LayerTiling1;
    // x = FarTilingScale, y = FarBlendStart, z = FarBlendEnd, w = SceneTimeSeconds
    float4 MaterialParams;
    // xy = ViewOriginD mod 400.0 XZ for jitter-free LWC texture phase; zw = unused
    float4 LWCOriginWrap;
};

struct TerrainRingPushConstants {
    float2 RingOriginRelXZ;
    float  RingCellMeters;
    float  RingExtentMeters;
    float  InnerHoleExtentMeters;
    uint   RingIndex;
    float  GeomorphStartMeters;
    float  GeomorphEndMeters;
};

inline float2 KiteTerrainWorldXZToAtlasUV(float2 relXZ, float4 atlasOriginAndInvSpanXZ, float4 atlasSpanAndTexelXZ) {
    float2 uv01 = (relXZ - atlasOriginAndInvSpanXZ.xy) * atlasOriginAndInvSpanXZ.zw;
    // Center sample over grid vertices so edge clamping maps texels 0..N-1 accurately.
    float2 halfTexel = 0.5 * atlasSpanAndTexelXZ.zw;
    return clamp(uv01 * (1.0 - atlasSpanAndTexelXZ.zw) + halfTexel, halfTexel, 1.0 - halfTexel);
}

inline float2 KiteTerrainWorldXZToDeformUV(float2 relXZ, float4 deformOriginAndInvSpan) {
    return saturate((relXZ - deformOriginAndInvSpan.xy) * deformOriginAndInvSpan.z);
}

inline bool KiteTerrainIsInAtlasBounds(float2 relXZ, float4 atlasOriginAndInvSpanXZ) {
    float2 uv01 = (relXZ - atlasOriginAndInvSpanXZ.xy) * atlasOriginAndInvSpanXZ.zw;
    return uv01.x >= -0.002 && uv01.x <= 1.002 && uv01.y >= -0.002 && uv01.y <= 1.002;
}

inline float KiteSampleTerrainBaseHeight(
    Texture2D<float> heightAtlas,
    SamplerState linearClamp,
    float2 relXZ,
    float4 atlasOriginAndInvSpanXZ,
    float4 atlasSpanAndTexelXZ,
    float4 heightAndSpacing,
    uint flags)
{
    float2 uv = KiteTerrainWorldXZToAtlasUV(relXZ, atlasOriginAndInvSpanXZ, atlasSpanAndTexelXZ);
    float rawVal = heightAtlas.SampleLevel(linearClamp, uv, 0.0).r;
    if ((flags & KITE_TERRAIN_CLIPMAP_FLAG_R32_FLOAT) != 0u) {
        return rawVal;
    }
    return lerp(heightAndSpacing.y, heightAndSpacing.z, rawVal);
}

inline float2 KiteSampleTerrainDeform(
    Texture2D<float2> deformGrid,
    SamplerState linearClamp,
    float2 relXZ,
    float4 deformOriginAndInvSpan,
    uint flags)
{
    if ((flags & KITE_TERRAIN_CLIPMAP_FLAG_HAS_DEFORM) == 0u || deformOriginAndInvSpan.z <= 1e-6) {
        return float2(0.0, 0.0);
    }
    float2 uv01 = (relXZ - deformOriginAndInvSpan.xy) * deformOriginAndInvSpan.z;
    if (uv01.x <= 0.0 || uv01.x >= 1.0 || uv01.y <= 0.0 || uv01.y >= 1.0) {
        return float2(0.0, 0.0);
    }
    float2 edgeFade = smoothstep(0.0, 0.04, uv01) * smoothstep(1.0, 0.96, uv01);
    float2 rg = deformGrid.SampleLevel(linearClamp, uv01, 0.0).rg;
    return rg * (edgeFade.x * edgeFade.y);
}

inline float KiteSampleTerrainWorldY(
    Texture2D<float> heightAtlas,
    Texture2D<float2> deformGrid,
    SamplerState linearClamp,
    float2 relXZ,
    TerrainClipmapConstants cb,
    out float outMudScorch)
{
    float baseH = KiteSampleTerrainBaseHeight(
        heightAtlas, linearClamp, relXZ,
        cb.AtlasOriginAndInvSpanXZ, cb.AtlasSpanAndTexelXZ,
        cb.HeightAndSpacing, cb.FlagsAndCounts.x);
    float2 def = KiteSampleTerrainDeform(
        deformGrid, linearClamp, relXZ, cb.DeformOriginAndInvSpan, cb.FlagsAndCounts.x);
    outMudScorch = saturate(def.y);
    return cb.HeightAndSpacing.x + baseH + def.x;
}

inline float3 KiteComputeTerrainNormalFiniteDiff(
    Texture2D<float> heightAtlas,
    Texture2D<float2> deformGrid,
    SamplerState linearClamp,
    float2 relXZ,
    float stepMeters,
    TerrainClipmapConstants cb)
{
    float eps = max(stepMeters, 0.25);
    float mUnused = 0.0;
    float hL = KiteSampleTerrainWorldY(heightAtlas, deformGrid, linearClamp, relXZ - float2(eps, 0.0), cb, mUnused);
    float hR = KiteSampleTerrainWorldY(heightAtlas, deformGrid, linearClamp, relXZ + float2(eps, 0.0), cb, mUnused);
    float hD = KiteSampleTerrainWorldY(heightAtlas, deformGrid, linearClamp, relXZ - float2(0.0, eps), cb, mUnused);
    float hU = KiteSampleTerrainWorldY(heightAtlas, deformGrid, linearClamp, relXZ + float2(0.0, eps), cb, mUnused);
    float3 n = float3(hL - hR, 2.0 * eps, hD - hU);
    float lenSq = dot(n, n);
    return (lenSq > 1e-12) ? (n * rsqrt(lenSq)) : float3(0.0, 1.0, 0.0);
}

inline uint KiteEncodeTerrainVisID(uint clipmapSlot, uint ringIdx, float depthZO) {
    uint depthKey23 = min(asuint(saturate(depthZO)) >> 7u, 0x007FFFFFu);
    return KITE_VIS_TERRAIN_CLIPMAP_TAG |
           ((clipmapSlot & 0xFu) << 27u) |
           ((ringIdx & 0xFu) << 23u) |
           depthKey23;
}

inline uint KiteDecodeTerrainVisClipSlot(uint packedVisID) {
    return (packedVisID >> 27u) & 0xFu;
}

inline uint KiteDecodeTerrainVisRingIndex(uint packedVisID) {
    return (packedVisID >> 23u) & 0xFu;
}

// Exact nearest-to-camera (Reversed-Z upper) bound for the rasterized terrain depth.
// Guarantees terrainRefZ >= trueTerrainZ so genuine terrain pixels never self-reject,
// while keeping ~15 ppm precision (0.06 mm at 4 m) to yield cleanly to closer Forward/Skeletal meshes.
inline float KiteDecodeTerrainVisUpperDepthZO(uint packedVisID) {
    uint depthKey23 = packedVisID & 0x007FFFFFu;
    return asfloat((depthKey23 << 7u) | 0x7Fu);
}

inline uint KiteComputeTerrainCorrespondenceID(uint clipmapSlot) {
    uint h = (clipmapSlot + 0x54455252u) * 0x9E3779B1u;
    h ^= (h >> 16u);
    h *= 0x7FEB352Du;
    h ^= (h >> 15u);
    return (h == 0u) ? 1u : h;
}

inline float KiteTerrainHash21(int2 p) {
    uint h = (asuint(p.x) * 0x27d4eb2du) ^ (asuint(p.y) * 0x165667b1u);
    h ^= h >> 15u; h *= 0x85ebca6bu;
    h ^= h >> 13u; h *= 0xc2b2ae35u;
    h ^= h >> 16u;
    return float(h & 0xFFFFu) * (1.0 / 65536.0);
}

inline float KiteTerrainValueNoise2D(float2 p) {
    float2 i = floor(p);
    float2 f = frac(p);
    float2 u = f * f * (3.0 - 2.0 * f);
    int2 ii = int2(i);
    float a = KiteTerrainHash21(ii + int2(0, 0));
    float b = KiteTerrainHash21(ii + int2(1, 0));
    float c = KiteTerrainHash21(ii + int2(0, 1));
    float d = KiteTerrainHash21(ii + int2(1, 1));
    return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

inline void KiteEvalTerrainMacroVariation(float2 worldXZ, out float outMacroVal, out float outMacroWarm) {
    float v0 = KiteTerrainValueNoise2D(worldXZ * 0.0055);
    float v1 = KiteTerrainValueNoise2D(worldXZ * 0.0170 + float2(13.7, 29.3));
    float v2 = KiteTerrainValueNoise2D(worldXZ * 0.0520 + float2(-41.1, 7.9));
    outMacroVal  = v0 * 0.50 + v1 * 0.33 + v2 * 0.17;
    float w0 = KiteTerrainValueNoise2D(worldXZ * 0.0045 + float2(71.3, -19.4));
    float w1 = KiteTerrainValueNoise2D(worldXZ * 0.0190 + float2(-23.8, 53.1));
    outMacroWarm = w0 * 0.65 + w1 * 0.35;
}

#endif // KITE_TERRAIN_HEIGHTFIELD_COMMON_HLSLI
