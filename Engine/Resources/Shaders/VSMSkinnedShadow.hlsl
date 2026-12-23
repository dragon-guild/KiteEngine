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
    uint     PhysicalTileCoordPacked;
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
StructuredBuffer<VSMViewDesc> g_VSMViews               : register(t1, space2);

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
    float4               PositionCS       : SV_Position;
    nointerpolation uint TileOriginPacked : TEXCOORD0;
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

    uint pageX = u_Push.VirtualPageCoordPacked & 0xFFFFu;
    uint pageY = (u_Push.VirtualPageCoordPacked >> 16u) & 0xFFFFu;
    uint tileX = u_Push.PhysicalTileCoordPacked & 0xFFFFu;
    uint tileY = (u_Push.PhysicalTileCoordPacked >> 16u) & 0xFFFFu;
    float dimF = float(max(view.TableLayoutAndFlags.y, 1u));
    float tpa = float(max(u_Push.TilesPerAxis, 1u));
    float s = dimF / tpa;
    float ox = (2.0 * (float(tileX) - float(pageX)) + dimF) / tpa - 1.0;
    float oy = 1.0 - (2.0 * (float(tileY) - float(pageY)) + dimF) / tpa;

    o.PositionCS = float4(s * cp.x + ox * cp.w, s * cp.y + oy * cp.w, cp.z, cp.w);
    o.TileOriginPacked = u_Push.PhysicalTileCoordPacked;
    return o;
}

void PSMain(VSMSkinnedOut input) {
    uint2 px = uint2(input.PositionCS.xy);
    uint pageSize = max(u_Push.PageSizeTexels, 1u);
    uint2 tileMinPx = uint2(input.TileOriginPacked & 0xFFFFu, (input.TileOriginPacked >> 16u) & 0xFFFFu) * pageSize;
    uint2 tileMaxPx = tileMinPx + pageSize;
    if (px.x < tileMinPx.x || px.x >= tileMaxPx.x ||
        px.y < tileMinPx.y || px.y >= tileMaxPx.y ||
        px.x >= u_Push.PoolDim || px.y >= u_Push.PoolDim) {
        discard;
    }

    uint depthU = asuint(saturate(input.PositionCS.z));
    if (depthU >= u_VSMPhysicalShadowPages[px]) {
        return;
    }

    InterlockedMin(u_VSMPhysicalShadowPages[px], depthU);
}
