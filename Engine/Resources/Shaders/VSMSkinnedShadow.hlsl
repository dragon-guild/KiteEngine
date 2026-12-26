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
// VSMSkinnedShadow.hlsl - UAV-Only Space-6 Skinned VSM Shadow Rasterizer
// Dual-compiled HLSL 2021 (DXIL & SPIR-V) for non-Nanite Space-6 skeletal meshes.
// Remaps light-space clip coordinates directly onto dirty physical VSM tiles and
// writes depth via attachmentless InterlockedMin into RWTexture2D<uint>.
// =============================================================================

#define KITE_SKIN_CONSTANTS_REGISTER b2
#include "SkinningCommon.hlsli"

struct VSMViewDesc {
    float4x4 LightViewProjection;
    float4x4 LightView;
    float4   LightPositionOrDir;
    int4     ToroidalPageOffset;
    uint4    TableLayoutAndFlags;
    float4   ProjectionParams;
};

struct VSMSkinnedPushConstants {
    float4x4 Model;
    uint     VSMViewIndex;
    uint     VirtualPageCoordPacked;
    uint     ChunkSpanPacked;
    uint     PoolDim;
    uint     PageSizeTexels;
    uint     TilesPerAxis;
    uint     Pad0;
    uint     Pad1;
};

#if defined(__spirv__)
[[vk::push_constant]]
VSMSkinnedPushConstants g_VSMSkinnedPush;
#define u_Push g_VSMSkinnedPush
#else
cbuffer VSMSkinnedPushCB : register(b0, space0) {
    VSMSkinnedPushConstants u_Push;
};
#endif

#if defined(__spirv__)
[[vk::image_format("r32ui")]]
#endif
RWTexture2D<uint>             u_VSMPhysicalShadowPages : register(u0, space2);
RWStructuredBuffer<uint>      u_VSMVirtualPageTable    : register(u1, space2);
StructuredBuffer<VSMViewDesc> g_VSMViews               : register(t2, space2);

struct SkinnedInput {
    float3 Position     : POSITION;
    float2 NormalOct    : NORMAL;
    float2 TangentOct   : TANGENT;
    float2 UV           : TEXCOORD0;
    float4 Color        : COLOR0;
    uint4  JointIndices : BLENDINDICES0;
    float4 JointWeights : BLENDWEIGHT0;
    float2 TexCoord1    : TEXCOORD1;
    uint   MorphAux     : TEXCOORD2;
};

struct VSMSkinnedOut {
    float4 PositionCS : SV_Position;
};

VSMSkinnedOut VSMain(SkinnedInput input) {
    VSMSkinnedOut o;
    float3 localPos = input.Position;
    KiteApplyMorphPosition(input.MorphAux, false, localPos);
    float3 skinnedPos = KiteSkinPosition(
        u_SkinCurrPaletteOffset, localPos, input.JointIndices, input.JointWeights);
    float4 wp = mul(u_Push.Model, float4(skinnedPos, 1.0));
    VSMViewDesc view = g_VSMViews[u_Push.VSMViewIndex];
    float4 cp = mul(view.LightViewProjection, wp);

    uint chunkOriginX = u_Push.VirtualPageCoordPacked & 0xFFFFu;
    uint chunkOriginY = (u_Push.VirtualPageCoordPacked >> 16u) & 0xFFFFu;
    float dimF = float(max(view.TableLayoutAndFlags.y, 1u));
    float tpa = float(max(u_Push.TilesPerAxis, 1u));
    float s = dimF / tpa;
    float ox = (dimF - 2.0 * float(chunkOriginX)) / tpa - 1.0;
    float oy = 1.0 + (2.0 * float(chunkOriginY) - dimF) / tpa;

    o.PositionCS = float4(s * cp.x + ox * cp.w, s * cp.y + oy * cp.w, cp.z, cp.w);
    return o;
}

void PSMain(VSMSkinnedOut input) {
    uint2 px = uint2(input.PositionCS.xy);
    uint pageSize = max(u_Push.PageSizeTexels, 1u);
    uint2 localTile = px / pageSize;
    uint2 chunkSpan = uint2(u_Push.ChunkSpanPacked & 0xFFFFu, (u_Push.ChunkSpanPacked >> 16u) & 0xFFFFu);
    if (localTile.x >= chunkSpan.x || localTile.y >= chunkSpan.y) {
        return;
    }

    VSMViewDesc view = g_VSMViews[u_Push.VSMViewIndex];
    uint dim = max(view.TableLayoutAndFlags.y, 1u);
    uint2 chunkOrigin = uint2(u_Push.VirtualPageCoordPacked & 0xFFFFu, (u_Push.VirtualPageCoordPacked >> 16u) & 0xFFFFu);
    uint2 vPage = chunkOrigin + localTile;
    if (vPage.x >= dim || vPage.y >= dim) {
        return;
    }

    uint2 tableCoord = vPage;
    if (view.TableLayoutAndFlags.z == 0u) {
        int dimI = int(dim);
        int wx = (int(vPage.x) + view.ToroidalPageOffset.x) % dimI;
        int wy = (int(vPage.y) + view.ToroidalPageOffset.y) % dimI;
        if (wx < 0) wx += dimI;
        if (wy < 0) wy += dimI;
        tableCoord = uint2(uint(wx), uint(wy));
    }

    uint entry = u_VSMVirtualPageTable[view.TableLayoutAndFlags.x + tableCoord.y * dim + tableCoord.x];
    if ((entry & 0x5000u) != 0x5000u) {
        return;
    }

    uint physPage = entry & 0x0FFFu;
    uint tpa = max(u_Push.TilesPerAxis, 1u);
    uint2 physTile = uint2(physPage % tpa, physPage / tpa);
    uint2 physPx = physTile * pageSize + (px - localTile * pageSize);
    if (physPx.x >= u_Push.PoolDim || physPx.y >= u_Push.PoolDim) {
        return;
    }

    uint depthU = asuint(saturate(input.PositionCS.z));
    if (depthU >= u_VSMPhysicalShadowPages[physPx]) {
        return;
    }

    InterlockedMin(u_VSMPhysicalShadowPages[physPx], depthU);
}
