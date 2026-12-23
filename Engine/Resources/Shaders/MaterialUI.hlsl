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
// MaterialUI.hlsl - Domain "UI" Shader Template (DXIL & SPIR-V)
// Evaluates KiteEvaluateMaterialUI unlit with premultiplied alpha output.
//
// Descriptor contract (zero Vulkan -fvk-b/t/s collision):
//   Set 0 (space0):
//     b0 : CanvasUIFrameCB (256 B, root CBV)
//     b2 : MaterialParameters (optional user scalar/vector CB from MaterialGraphHLSL)
//   Set 1 (space1, optional):
//     t0..tK / s0..sK : User Texture2D / SamplerState bindings from MaterialGraphHLSL
// =============================================================================

cbuffer CanvasUIFrameCB : register(b0, space0) {
    float4 u_ViewportAndTime; // x = ViewportWidth, y = ViewportHeight, z = DPIScale, w = TimeSeconds
    float4 u_Reserved[15];    // 240 B padding -> 256 B aligned
};

// Graph context globals (kept ABI-compatible with shared expression lowerings)
static float3 g_KiteGraphWorldNormal     = float3(0.0, 0.0, 1.0);
static float4 g_KiteGraphWorldTangent    = float4(1.0, 0.0, 0.0, 1.0);
static float3 g_KiteGraphViewDir         = float3(0.0, 0.0, 1.0);
static float  g_KiteGraphTime            = 0.0;
static float3 g_KiteGraphWorldPos        = float3(0.0, 0.0, 0.0);
static float3 g_KiteGraphLocalPos        = float3(0.0, 0.0, 0.0);
static float4 g_KiteGraphVertexColor     = float4(1.0, 1.0, 1.0, 1.0);
static float2 g_KiteGraphUV1             = float2(0.0, 0.0);
#ifndef KITE_GRAPH_UV23_DEFINED
#define KITE_GRAPH_UV23_DEFINED 1
static float2 g_KiteGraphUV2             = float2(0.0, 0.0);
static float2 g_KiteGraphUV2DX           = float2(0.0, 0.0);
static float2 g_KiteGraphUV2DY           = float2(0.0, 0.0);
static float2 g_KiteGraphUV3             = float2(0.0, 0.0);
static float2 g_KiteGraphUV3DX           = float2(0.0, 0.0);
static float2 g_KiteGraphUV3DY           = float2(0.0, 0.0);
#endif
static float3 g_KiteGraphCameraPos       = float3(0.0, 0.0, 0.0);
static float3 g_KiteGraphObjectPos       = float3(0.0, 0.0, 0.0);
static float4 g_KiteGraphObjectBounds    = float4(0.5, 0.5, 0.5, 0.8660254);
static float  g_KiteGraphInstanceRandom  = 0.0;
static float4 g_KiteGraphGroundColorTint = float4(1.0, 1.0, 1.0, 1.0);
static float4 g_KiteGraphScreenPos       = float4(0.0, 0.0, 0.0, 0.0);
static float  g_KiteGraphSceneDepth      = 0.0;
static float  g_KiteGraphPixelDepth      = 0.0;
static float  g_KiteGraphIsFrontFace     = 1.0;
static float3 g_KiteGraphSunDir          = float3(0.0, 1.0, 0.0);

float4 KiteEvaluateDitherTemporalAA(float alpha, float offset, float2 pixelPos, float timeSec) {
    float2 magic = float2(0.06711056, 0.00583715);
    float n = frac(52.9829189 * frac(dot(pixelPos + floor(timeSec * 60.0) * 5.588238, magic)));
    float t = saturate(alpha + (n - 0.5) * 0.25 + offset * 0.0);
    return float4(t, t, t, t);
}

// @KITE_GRAPH_DECLARATIONS@

// @KITE_GRAPH_UI_FUNCTION@

struct VSInput {
    float2 ScreenPos     : POSITION;
    float2 UV            : TEXCOORD0;
    float4 Color         : COLOR0;
    float4 BorderColor   : COLOR1;
    float2 QuadSize      : TEXCOORD1;
    float  CornerRadius  : RADIUS;
    float  BorderWidth   : BORDER;
    float2 AngleRange    : ANGLERANGE;
    uint   TextureIndex  : TEXINDEX;
    uint   PrimitiveType : PRIMTYPE;
};

struct PSInput {
    float4 PositionCS    : SV_Position;
    float2 UV            : TEXCOORD0;
    float4 Color         : COLOR0;
    float4 BorderColor   : COLOR1;
    float2 QuadSize      : TEXCOORD1;
    float  CornerRadius  : RADIUS;
    float  BorderWidth   : BORDER;
    float2 AngleRange    : ANGLERANGE;
    nointerpolation uint TextureIndex  : TEXINDEX;
    nointerpolation uint PrimitiveType : PRIMTYPE;
};

PSInput VSMain(VSInput input) {
    PSInput output;
    float2 vp = u_ViewportAndTime.xy;
    if (vp.x <= 0.0) vp.x = 1920.0;
    if (vp.y <= 0.0) vp.y = 1080.0;

    output.PositionCS.x = (input.ScreenPos.x / vp.x) * 2.0 - 1.0;
    output.PositionCS.y = 1.0 - (input.ScreenPos.y / vp.y) * 2.0;
    output.PositionCS.z = 0.0;
    output.PositionCS.w = 1.0;

    output.UV = input.UV;
    output.Color = input.Color;
    output.BorderColor = input.BorderColor;
    output.QuadSize = input.QuadSize;
    output.CornerRadius = input.CornerRadius;
    output.BorderWidth = input.BorderWidth;
    output.AngleRange = input.AngleRange;
    output.TextureIndex = input.TextureIndex;
    output.PrimitiveType = input.PrimitiveType;
    return output;
}

float4 PSMain(PSInput input) : SV_Target {
    const float2 vp = max(u_ViewportAndTime.xy, float2(1.0, 1.0));
    g_KiteGraphTime = u_ViewportAndTime.w;
    g_KiteGraphVertexColor = input.Color;
    g_KiteGraphUV1 = input.UV;
    g_KiteGraphUV2 = input.UV;
    g_KiteGraphUV3 = input.UV;
    g_KiteGraphLocalPos = float3(input.UV, 0.0);
    g_KiteGraphWorldPos = float3(input.PositionCS.xy, 0.0);
    g_KiteGraphScreenPos = float4(input.PositionCS.xy / vp, input.PositionCS.xy);

    float3 finalColor = input.Color.rgb;
    float opacity = input.Color.a;
    KiteEvaluateMaterialUI(input.UV, finalColor, opacity);

    const float a = saturate(opacity);
    return float4(max(finalColor, float3(0.0, 0.0, 0.0)) * a, a);
}
