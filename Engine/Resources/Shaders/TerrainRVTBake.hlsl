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

// TerrainRVTBake.hlsl - M54 Wave 4 Budgeted Runtime Virtual Texture Page Baker
// Dual-compiled HLSL 2021 (DXIL SM 6.0 & Vulkan 1.3 SPIR-V).

#include "MaterialHeightCommon.hlsli"

cbuffer TerrainRVTBakeCB : register(b0, space0) {
    float4 g_TileInfo0;      // xy = TileOriginRelXZ, z = TileWorldSizeMeters, w = PageResolution
    float4 g_TileInfo1;      // xy = SlotOriginPx, z = BorderTexels, w = LayerCount
    float4 g_MaterialInfo;   // x = TilingScale, y = FarTilingScale, z = HeightContrast, w = ChunkCount
    float4 g_ChunkRect[4];   // xy = ChunkMinRelXZ, zw = max(1e-4, ChunkSizeXZ)
    float4 g_ChunkSlices;    // ChunkSliceIndex for chunks 0..3
};

Texture2DArray<float4> g_AlbedoArray      : register(t0, space1);
Texture2DArray<float4> g_NormalArray      : register(t1, space1);
Texture2DArray<float4> g_ORMArray         : register(t2, space1);
Texture2DArray<float4> g_SplatWeight0     : register(t3, space1);
Texture2DArray<float4> g_SplatWeight1     : register(t4, space1);

#if defined(__spirv__)
[[vk::image_format("rgba8")]]
#endif
RWTexture2D<float4> out_RVTAlbedoRoughAtlas : register(u5, space1);

#if defined(__spirv__)
[[vk::image_format("rgba8")]]
#endif
RWTexture2D<float4> out_RVTNormalORMAtlas   : register(u6, space1);

SamplerState g_LinearRepeat : register(s0, space1);
SamplerState g_LinearClamp  : register(s1, space1);

float3 LinearToSRGB(float3 lin) {
    float3 c = max(lin, float3(0.0, 0.0, 0.0));
    float3 low = c * 12.92;
    float3 high = 1.055 * pow(c, 1.0 / 2.4) - 0.055;
    return float3(
        c.r <= 0.0031308 ? low.r : high.r,
        c.g <= 0.0031308 ? low.g : high.g,
        c.b <= 0.0031308 ? low.b : high.b);
}

[numthreads(8, 8, 1)]
void CSTerrainRVTBake(uint3 tid : SV_DispatchThreadID) {
    uint pageRes = uint(max(4.0, g_TileInfo0.w));
    if (tid.x >= pageRes || tid.y >= pageRes) {
        return;
    }

    float border = g_TileInfo1.z;
    float innerRes = max(1.0, float(pageRes) - 2.0 * border);
    float2 tileLocalUV = (float2(tid.xy) + 0.5 - border) / innerRes;
    float2 wpXZ = g_TileInfo0.xy + tileLocalUV * g_TileInfo0.z;

    // Resolve covering chunk for (wpXZ) including 2-texel border gutter across chunk seams.
    uint chunkCount = clamp(uint(g_MaterialInfo.w + 0.5), 1u, 4u);
    uint bestChunk = 0u;
    float bestDistSq = 1e30;
    [unroll] for (uint ci = 0u; ci < 4u; ++ci) {
        if (ci >= chunkCount) break;
        float2 cMin = g_ChunkRect[ci].xy;
        float2 cSize = max(float2(1e-4, 1e-4), g_ChunkRect[ci].zw);
        float2 clamped = clamp(wpXZ, cMin, cMin + cSize);
        float2 d = wpXZ - clamped;
        float dSq = dot(d, d);
        if (dSq < bestDistSq) {
            bestDistSq = dSq;
            bestChunk = ci;
        }
    }

    float2 chunkMin = g_ChunkRect[bestChunk].xy;
    float2 chunkSize = max(float2(1e-4, 1e-4), g_ChunkRect[bestChunk].zw);
    float2 chunkUV = saturate((wpXZ - chunkMin) / chunkSize);
    float slice = (bestChunk == 0u) ? g_ChunkSlices.x
                : ((bestChunk == 1u) ? g_ChunkSlices.y
                : ((bestChunk == 2u) ? g_ChunkSlices.z : g_ChunkSlices.w));
    slice = max(0.0, slice);

    float lc = clamp(g_TileInfo1.w, 1.0, 8.0);
    float4 sw0 = g_SplatWeight0.SampleLevel(g_LinearClamp, float3(chunkUV, slice), 0.0);
    float4 sw1 = (lc > 4.5) ? g_SplatWeight1.SampleLevel(g_LinearClamp, float3(chunkUV, slice), 0.0) : float4(0.0, 0.0, 0.0, 0.0);

    float w[8];
    w[0] = sw0.x;
    w[1] = sw0.y * step(1.5, lc);
    w[2] = sw0.z * step(2.5, lc);
    w[3] = sw0.w * step(3.5, lc);
    w[4] = sw1.x * step(4.5, lc);
    w[5] = sw1.y * step(5.5, lc);
    w[6] = sw1.z * step(6.5, lc);
    w[7] = sw1.w * step(7.5, lc);

    uint topIdx[4] = { 0u, 0u, 0u, 0u };
    float topW[4] = { 0.0, 0.0, 0.0, 0.0 };
    [unroll] for (uint li = 0u; li < 8u; ++li) {
        float wi = w[li];
        if (wi > topW[0]) {
            topW[3] = topW[2]; topIdx[3] = topIdx[2];
            topW[2] = topW[1]; topIdx[2] = topIdx[1];
            topW[1] = topW[0]; topIdx[1] = topIdx[0];
            topW[0] = wi;      topIdx[0] = li;
        } else if (wi > topW[1]) {
            topW[3] = topW[2]; topIdx[3] = topIdx[2];
            topW[2] = topW[1]; topIdx[2] = topIdx[1];
            topW[1] = wi;      topIdx[1] = li;
        } else if (wi > topW[2]) {
            topW[3] = topW[2]; topIdx[3] = topIdx[2];
            topW[2] = wi;      topIdx[2] = li;
        } else if (wi > topW[3]) {
            topW[3] = wi;      topIdx[3] = li;
        }
    }

    float wSum = topW[0] + topW[1] + topW[2] + topW[3];
    if (wSum <= 1e-5) {
        topIdx[0] = 0u;
        topW[0] = 1.0;
        wSum = 1.0;
    }
    float invSum = 1.0 / wSum;
    topW[0] *= invSum;
    topW[1] *= invSum;
    topW[2] *= invSum;
    topW[3] *= invSum;

    float tScale = max(1e-4, g_MaterialInfo.x);
    float2 uvNear = wpXZ * tScale;

    float texW = 0.0, texH = 0.0, texElems = 0.0, texMips = 0.0;
    g_AlbedoArray.GetDimensions(0, texW, texH, texElems, texMips);
    float bakeLod = (texMips > 1.0 && texW > 1.0)
        ? clamp(log2(max(1e-5, tScale * (g_TileInfo0.z / innerRes) * max(texW, texH))) - 0.5, 0.0, texMips - 1.0)
        : 0.0;

    // Exact same simplex/hex 3-tap anti-tiling setup as TerrainSplatBlend.
    float2 st = uvNear * 0.65;
    float2 skew = float2(st.x * 1.15470054, st.y - st.x * 0.57735027);
    float2 baseCell = floor(skew);
    float2 bar = frac(skew);
    float2 sv[3];
    sv[0] = baseCell;
    sv[1] = baseCell + ((bar.x > bar.y) ? float2(1.0, 0.0) : float2(0.0, 1.0));
    sv[2] = baseCell + float2(1.0, 1.0);
    float sbw[3];
    if (bar.x > bar.y) {
        sbw[0] = 1.0 - bar.x;
        sbw[1] = bar.x - bar.y;
        sbw[2] = bar.y;
    } else {
        sbw[0] = 1.0 - bar.y;
        sbw[1] = bar.y - bar.x;
        sbw[2] = bar.x;
    }
    float sbwTrim[3];
    sbwTrim[0] = max(sbw[0] - 0.20, 0.0);
    sbwTrim[1] = max(sbw[1] - 0.20, 0.0);
    sbwTrim[2] = max(sbw[2] - 0.20, 0.0);

    float2 stUV[3];
    float stCos[3];
    float stSin[3];
    [unroll] for (uint ti = 0u; ti < 3u; ++ti) {
        uint hx = asuint(int(sv[ti].x));
        uint hy = asuint(int(sv[ti].y));
        uint hh = (hx * 0x27d4eb2du) ^ (hy * 0x165667b1u);
        hh ^= hh >> 15; hh *= 0x85ebca6bu;
        hh ^= hh >> 13; hh *= 0xc2b2ae35u;
        hh ^= hh >> 16;
        float2 off = float2(float(hh & 0x3FFu), float((hh >> 10) & 0x3FFu)) * (1.0 / 1024.0);
        float ang = (float((hh >> 20) & 0x3FFu) * (1.0 / 1024.0) - 0.5) * 6.2831853;
        float cs = cos(ang);
        float sn = sin(ang);
        stCos[ti] = cs;
        stSin[ti] = sn;
        stUV[ti] = float2(uvNear.x * cs - uvNear.y * sn, uvNear.x * sn + uvNear.y * cs) + off;
    }

    // Exact same macro low-frequency tint & roughness noise.
    float2 mc = wpXZ * (tScale * 0.08);
    float2 mi = floor(mc);
    float2 mf = frac(mc);
    float2 mu = mf * mf * (3.0 - 2.0 * mf);
    float mh[4];
    [unroll] for (uint qi = 0u; qi < 4u; ++qi) {
        uint qx = asuint(int(mi.x) + int(qi & 1u));
        uint qy = asuint(int(mi.y) + int(qi >> 1u));
        uint qh = (qx * 0x45d9f3bu) ^ (qy * 0x119de1f3u);
        qh ^= qh >> 16; qh *= 0x45d9f3bu; qh ^= qh >> 16;
        mh[qi] = float(qh & 0xFFFFu) * (1.0 / 65536.0);
    }
    float mn = lerp(lerp(mh[0], mh[1], mu.x), lerp(mh[2], mh[3], mu.x), mu.y);
    float3 macroTint = lerp(float3(0.88, 0.87, 0.84), float3(1.12, 1.11, 1.06), mn);
    float macroRoughMul = lerp(0.93, 1.07, mn);

    float3 outAlb = float3(0.0, 0.0, 0.0);
    float3 outNrm = float3(0.0, 0.0, 0.0);
    float outAO = 0.0;
    float outRgh = 0.0;
    float outMet = 0.0;
    float bwSum = 0.0;
    float hc = max(0.01, g_MaterialInfo.z);

    [loop] for (int k = 0; k < 4; ++k) {
        if (topW[k] <= 0.01) break;
        float layerF = float(topIdx[k]);
        float3 hexA = float3(0.0, 0.0, 0.0);
        float2 hexN = float2(0.0, 0.0);
        float4 hexO = float4(0.0, 0.0, 0.0, 0.0);
        float hexW = 0.0;
        [unroll] for (uint si = 0u; si < 3u; ++si) {
            if (sbwTrim[si] > 0.0) {
                float c = stCos[si];
                float s = stSin[si];
                float3 aT = g_AlbedoArray.SampleLevel(g_LinearRepeat, float3(stUV[si], layerF), bakeLod).rgb;
                float2 nr = g_NormalArray.SampleLevel(g_LinearRepeat, float3(stUV[si], layerF), bakeLod).xy * 2.0 - 1.0;
                float2 nT = float2(nr.x * c + nr.y * s, -nr.x * s + nr.y * c);
                float4 oT = g_ORMArray.SampleLevel(g_LinearRepeat, float3(stUV[si], layerF), bakeLod);
                float tw = sbwTrim[si] * sbwTrim[si] * max(0.25, 1.0 + (oT.r - 0.5) * 0.35);
                hexA += aT * tw;
                hexN += nT * tw;
                hexO += oT * tw;
                hexW += tw;
            }
        }
        float hexInv = 1.0 / max(1e-5, hexW);
        float3 aSample = hexA * hexInv * macroTint;
        float2 nSampleXY = hexN * hexInv;
        float4 oSample = hexO * hexInv;
        oSample.r = saturate(oSample.r);
        oSample.g = clamp(oSample.g * macroRoughMul, 0.04, 1.0);
        float nz = sqrt(saturate(1.0 - dot(nSampleXY, nSampleXY)));
        float3 nSample = normalize(float3(nSampleXY, max(nz, 1e-4)));
        float bw = topW[k] * exp2(clamp((oSample.a - 0.5) * hc * 8.0, -8.0, 8.0));

        outAlb += aSample * bw;
        outNrm += nSample * bw;
        outAO += oSample.r * bw;
        outRgh += oSample.g * bw;
        outMet += oSample.b * bw;
        bwSum += bw;
    }

    float invBw = (bwSum > 1e-6) ? (1.0 / bwSum) : 1.0;
    outAlb *= invBw;
    outAO = saturate(outAO * invBw);
    outRgh = saturate(outRgh * invBw);
    outMet = saturate(outMet * invBw);
    outNrm = outNrm * invBw;
    float nLen = length(outNrm);
    outNrm = (nLen > 1e-5) ? (outNrm / nLen) : float3(0.0, 0.0, 1.0);

    uint2 dstPx = uint2(g_TileInfo1.xy) + tid.xy;
    out_RVTAlbedoRoughAtlas[dstPx] = float4(LinearToSRGB(saturate(outAlb)), outRgh);
    out_RVTNormalORMAtlas[dstPx] = float4(saturate(outNrm.xy * 0.5 + 0.5), outAO, outMet);
}
