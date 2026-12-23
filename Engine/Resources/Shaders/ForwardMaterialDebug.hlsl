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

// KiteEngine Material Debug View GBuffer & Forward Quad Overdraw Shader (M53 S26)
// Executed ONLY when MaterialDebugViewMode != Lit.

#include "VisGBufferCommon.hlsli"

cbuffer ForwardDebugObjectCB : register(b0, space0) {
    float4x4 g_World;
    float4x4 g_ViewProj;
    float4 g_BaseColor;
    float4 g_Emissive;
    float4 g_Params;   // x=Roughness, y=Metallic, z=AO, w=ShadingModelID
    uint4  g_Meta;     // x=MaterialID, y=InstructionCount (0xFFFFFFFF=unavailable), z=GBufferFlags, w=0
};

struct VSInput {
    float3 Position : POSITION;
    float3 Normal   : NORMAL;
};

struct VSOutput {
    float4 Position    : SV_Position;
    float3 WorldNormal : TEXCOORD0;
};

VSOutput VSMain(VSInput input) {
    VSOutput output;
    float4 worldPos = mul(g_World, float4(input.Position, 1.0));
    output.Position = mul(g_ViewProj, worldPos);
    output.WorldNormal = normalize(mul((float3x3)g_World, input.Normal));
    return output;
}

struct PSOutput {
    float4 GBuffer0 : SV_Target0; // rgb=BaseColor, a=AO
    float4 GBuffer1 : SV_Target1; // rg=OctNormal, b=Roughness, a=Metallic
    float4 GBuffer2 : SV_Target2; // rgb=Emissive, a=PackedShadingMeta
    uint2  Meta     : SV_Target3; // x=MaterialID, y=InstructionCount (0xFFFFFFFF=unavailable)
};

PSOutput PSMain(VSOutput input) {
    PSOutput o;
    float3 N = normalize(input.WorldNormal);
    o.GBuffer0 = float4(saturate(g_BaseColor.rgb), saturate(g_Params.z));
    o.GBuffer1 = float4(KiteOctEncodeNormal(N), saturate(g_Params.x), saturate(g_Params.y));
    const uint shadingModelId = (uint)round(max(g_Params.w, 0.0));
    o.GBuffer2 = float4(max(g_Emissive.rgb, 0.0), KitePackGBufferShadingMeta(shadingModelId, g_Meta.z));
    o.Meta = uint2(g_Meta.x, g_Meta.y);
    return o;
}

RWTexture2D<uint> g_QuadOverdrawUAV : register(u0, space1);

[earlydepthstencil]
void PSQuadOverdrawMain(VSOutput input) {
    uint2 quadCoord = uint2(input.Position.xy) >> 1;
    InterlockedAdd(g_QuadOverdrawUAV[quadCoord], 1u);
}
