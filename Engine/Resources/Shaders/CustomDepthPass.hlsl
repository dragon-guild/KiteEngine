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
// CustomDepthPass.hlsl - CustomDepth (D32_FLOAT Reverse-Z) + CustomStencil (R8_UINT)
// Supports static meshes, Nanite indexed LOD fallback, and vertex/compute skinning.
// Strictly preserves 16-byte push constants (space0) and single-set space1 table.
// =============================================================================

#if defined(__spirv__)
struct CustomDepthPushConstants_t {
    uint4 DrawMeta; // x = drawIndex
};
[[vk::push_constant]] CustomDepthPushConstants_t CustomDepthPushConstants;
#define u_CustomDepthDrawMeta (CustomDepthPushConstants.DrawMeta)
#else
cbuffer CustomDepthPushConstants : register(b0, space0) {
    uint4 u_CustomDepthDrawMeta; // x = drawIndex
};
#endif

cbuffer CustomDepthPassCB : register(b0, space1) {
    float4x4 u_ViewProjection;
    uint4    u_PassParams;
};

struct CustomDepthDrawRecord {
    float4x4 WorldMatrix;
    uint4    Meta; // x = StencilValue (0..255), y = BoneRowOffset (3 * joint rows), z = JointCount, w = Flags
};

StructuredBuffer<CustomDepthDrawRecord> g_CustomDepthDraws : register(t1, space1);
StructuredBuffer<float4>                g_SkinBoneRows     : register(t2, space1);

struct VSInputStatic {
    float3 Position : POSITION;
};

struct VSInputSkinned {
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

struct VSOutput {
    float4 PositionCS   : SV_Position;
    nointerpolation uint StencilValue : TEXCOORD0;
};

VSOutput VSMain(VSInputStatic input) {
    const uint drawIdx = u_CustomDepthDrawMeta.x;
    const CustomDepthDrawRecord rec = g_CustomDepthDraws[drawIdx];
    const float4 worldPos = mul(rec.WorldMatrix, float4(input.Position, 1.0f));
    VSOutput outVert;
    outVert.PositionCS = mul(u_ViewProjection, worldPos);
    outVert.StencilValue = rec.Meta.x & 0xFFu;
    return outVert;
}

float3 SkinPositionLBS(float3 pos, uint boneRowOffset, uint jointCount, uint4 joints, float4 weights) {
    if (jointCount == 0u) {
        return pos;
    }
    const float wSum = weights.x + weights.y + weights.z + weights.w;
    if (wSum <= 1e-5f) {
        return pos;
    }
    const float4 normW = weights / wSum;
    float4 r0 = float4(0.0f, 0.0f, 0.0f, 0.0f);
    float4 r1 = float4(0.0f, 0.0f, 0.0f, 0.0f);
    float4 r2 = float4(0.0f, 0.0f, 0.0f, 0.0f);
    const uint maxJ = jointCount - 1u;
    [unroll]
    for (uint lane = 0u; lane < 4u; ++lane) {
        const float w = (lane == 0u) ? normW.x : ((lane == 1u) ? normW.y : ((lane == 2u) ? normW.z : normW.w));
        const uint j = min((lane == 0u) ? joints.x : ((lane == 1u) ? joints.y : ((lane == 2u) ? joints.z : joints.w)), maxJ);
        if (w > 0.0f) {
            const uint baseRow = boneRowOffset + j * 3u;
            r0 += g_SkinBoneRows[baseRow + 0u] * w;
            r1 += g_SkinBoneRows[baseRow + 1u] * w;
            r2 += g_SkinBoneRows[baseRow + 2u] * w;
        }
    }
    const float4 p4 = float4(pos, 1.0f);
    return float3(dot(r0, p4), dot(r1, p4), dot(r2, p4));
}

VSOutput VSMainSkinned(VSInputSkinned input) {
    const uint drawIdx = u_CustomDepthDrawMeta.x;
    const CustomDepthDrawRecord rec = g_CustomDepthDraws[drawIdx];
    const float3 localPos = SkinPositionLBS(
        input.Position, rec.Meta.y, rec.Meta.z, input.JointIndices, input.JointWeights);
    const float4 worldPos = mul(rec.WorldMatrix, float4(localPos, 1.0f));
    VSOutput outVert;
    outVert.PositionCS = mul(u_ViewProjection, worldPos);
    outVert.StencilValue = rec.Meta.x & 0xFFu;
    return outVert;
}

uint PSMain(VSOutput input) : SV_Target0 {
    return input.StencilValue & 0xFFu;
}
