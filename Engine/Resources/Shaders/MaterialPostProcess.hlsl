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
// MaterialPostProcess.hlsl - Domain "PostProcess" Shader Template (DXIL & SPIR-V)
// Evaluates KiteEvaluateMaterialPostProcess across 4 injection locations:
//   0 = BeforeTranslucency (InternalRenderExtent)
//   1 = BeforeBloom        (InternalRenderExtent)
//   2 = ReplacingTonemapper (OutputDisplayExtent)
//   3 = AfterTonemapping   (OutputDisplayExtent)
//
// Descriptor contract (zero Vulkan -fvk-b/t/s collision):
//   PushConstants (16 B): [[vk::push_constant]] (SPIR-V) / b0, space10 (DXIL)
//   Set 0 (space0):
//     b1 : PostProcessFrameCB (192 B)
//     b2 : MaterialParameters (user scalar/vector params from MaterialGraphHLSL)
//     t3..t12 : SceneTextures (PostProcessInput0 .. CustomStencil)
//     s0..s1  : LinearClamp / PointClamp samplers
//   Set 1 (space1, optional):
//     t0..tK / s0..sK : User Texture2D / SamplerState bindings from MaterialGraphHLSL
// =============================================================================

#include "KiteDepthCommon.hlsli"
#include "VisGBufferCommon.hlsli"

#define KITE_SCENE_TEXTURE_POST_PROCESS_INPUT0 0u
#define KITE_SCENE_TEXTURE_SCENE_COLOR         1u
#define KITE_SCENE_TEXTURE_SCENE_DEPTH         2u
#define KITE_SCENE_TEXTURE_WORLD_NORMAL        3u
#define KITE_SCENE_TEXTURE_BASE_COLOR          4u
#define KITE_SCENE_TEXTURE_ROUGHNESS           5u
#define KITE_SCENE_TEXTURE_METALLIC            6u
#define KITE_SCENE_TEXTURE_SHADING_MODEL       7u
#define KITE_SCENE_TEXTURE_VELOCITY            8u
#define KITE_SCENE_TEXTURE_CUSTOM_DEPTH        9u
#define KITE_SCENE_TEXTURE_CUSTOM_STENCIL      10u

#define KITE_PP_FLAG_REPLACING_TONEMAPPER      1u
#define KITE_PP_FLAG_FORCE_ALPHA_OPAQUE        2u

#if defined(__spirv__)
struct PostProcessPushConstants_t {
    uint4 Params; // x = asuint(BlendWeight), y = LocationIndex, z = Flags, w = Reserved
};
[[vk::push_constant]] PostProcessPushConstants_t PostProcessPushConstants;
#define u_PostProcessPush (PostProcessPushConstants.Params)
#else
cbuffer PostProcessPushConstants : register(b0, space10) {
    uint4 u_PostProcessPush;
};
#endif

cbuffer PostProcessFrameCB : register(b1, space0) {
    float4 u_InternalSizeAndInvSize; // xy = Internal width/height, zw = 1/width, 1/height
    float4 u_OutputSizeAndInvSize;   // xy = Output width/height,   zw = 1/width, 1/height
    float4 u_TargetSizeAndInvSize;   // xy = Active target w/h,     zw = 1/w, 1/h
    float4 u_CameraPosAndTime;       // xyz = Camera World Pos,     w = TimeSeconds
    float4 u_CameraForwardAndNear;   // xyz = Camera Forward,       w = NearPlane
    float4 u_SunDirAndFar;           // xyz = Sun Direction,        w = FarPlane
    float4 u_ProjParams;             // x = Near, y = Far, z = IsReversedZ, w = IsVisBufferActive
    column_major float4x4 u_InvViewProjection;
    uint4  u_AvailableMaskAndMeta;   // x = SceneTextureMask, y = LocationIndex, z = Flags, w = Reserved
};

Texture2D<float4> u_PPInput0        : register(t3, space0);
Texture2D<float4> u_PPSceneColor    : register(t4, space0);
Texture2D<float>  u_PPSceneDepth    : register(t5, space0);
Texture2D<float4> u_PPWorldNormal   : register(t6, space0);
Texture2D<float4> u_PPGBuffer0      : register(t7, space0);
Texture2D<float4> u_PPGBuffer1      : register(t8, space0);
Texture2D<float4> u_PPGBuffer2      : register(t9, space0);
Texture2D<float2> u_PPVelocity      : register(t10, space0);
Texture2D<float>  u_PPCustomDepth   : register(t11, space0);
Texture2D<uint>   u_PPCustomStencil : register(t12, space0);

SamplerState u_PPLinearClamp : register(s0, space0);
SamplerState u_PPPointClamp  : register(s1, space0);

// Graph context globals (kept ABI-compatible with shared expression lowerings)
static float3 g_KiteGraphWorldNormal     = float3(0.0, 1.0, 0.0);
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
static float3 g_KiteGraphSunDir          = float3(0.45, 0.85, 0.25);

float4 KiteEvaluateDitherTemporalAA(float alpha, float offset, float2 pixelPos, float timeSec) {
    float2 magic = float2(0.06711056, 0.00583715);
    float n = frac(52.9829189 * frac(dot(pixelPos + floor(timeSec * 60.0) * 5.588238, magic)));
    float t = saturate(alpha + (n - 0.5) * 0.25 + offset * 0.0);
    return float4(t, t, t, t);
}

bool KiteIsSceneTextureAvailable(uint sceneTexId) {
    return (u_AvailableMaskAndMeta.x & (1u << sceneTexId)) != 0u;
}

bool KiteUseOutputExtentForSceneTex(uint sceneTexId) {
    // PostProcessInput0 uses OutputDisplayExtent at ReplacingTonemapper (2) / AfterTonemapping (3),
    // and InternalRenderExtent before TAA/Tonemapping.
    return (sceneTexId == KITE_SCENE_TEXTURE_POST_PROCESS_INPUT0) && (u_AvailableMaskAndMeta.y >= 2u);
}

float2 KiteSceneTextureSize(uint sceneTexId) {
    return KiteUseOutputExtentForSceneTex(sceneTexId) ? u_OutputSizeAndInvSize.xy : u_InternalSizeAndInvSize.xy;
}

float2 KiteSceneTextureInvSize(uint sceneTexId) {
    return KiteUseOutputExtentForSceneTex(sceneTexId) ? u_OutputSizeAndInvSize.zw : u_InternalSizeAndInvSize.zw;
}

int3 KiteSceneTextureLoadCoord(float2 uv, float2 size) {
    int2 maxCoord = max(int2(int(size.x) - 1, int(size.y) - 1), int2(0, 0));
    int2 coord = clamp(int2(floor(saturate(uv) * size)), int2(0, 0), maxCoord);
    return int3(coord, 0);
}

float4 KiteSampleSceneTexture(uint sceneTexId, float2 uv, bool filtered) {
    if (!KiteIsSceneTextureAvailable(sceneTexId)) {
        if (sceneTexId == KITE_SCENE_TEXTURE_SCENE_DEPTH || sceneTexId == KITE_SCENE_TEXTURE_CUSTOM_DEPTH) {
            return float4(u_ProjParams.y, 0.0, 0.0, 0.0);
        }
        return float4(0.0, 0.0, 0.0, 0.0);
    }

    const float2 clampedUV = saturate(uv);
    switch (sceneTexId) {
        case KITE_SCENE_TEXTURE_POST_PROCESS_INPUT0:
            return filtered
                ? u_PPInput0.SampleLevel(u_PPLinearClamp, clampedUV, 0.0)
                : u_PPInput0.SampleLevel(u_PPPointClamp, clampedUV, 0.0);
        case KITE_SCENE_TEXTURE_SCENE_COLOR:
            return filtered
                ? u_PPSceneColor.SampleLevel(u_PPLinearClamp, clampedUV, 0.0)
                : u_PPSceneColor.SampleLevel(u_PPPointClamp, clampedUV, 0.0);
        case KITE_SCENE_TEXTURE_SCENE_DEPTH: {
            float rawDepth = u_PPSceneDepth.SampleLevel(u_PPPointClamp, clampedUV, 0.0).r;
            float linDepth = KiteLinearizeSceneDepthFromNearFar(rawDepth, u_ProjParams.x, u_ProjParams.y, u_ProjParams.z > 0.5);
            return float4(linDepth, rawDepth, 0.0, 1.0);
        }
        case KITE_SCENE_TEXTURE_WORLD_NORMAL: {
            if (u_ProjParams.w > 0.5) {
                float4 gb1 = u_PPGBuffer1.SampleLevel(u_PPPointClamp, clampedUV, 0.0);
                float3 n = KiteOctDecodeNormal(gb1.xy);
                return float4(n, 1.0);
            }
            float4 wn = u_PPWorldNormal.SampleLevel(u_PPPointClamp, clampedUV, 0.0);
            return float4(normalize(wn.xyz * 2.0 - 1.0), wn.a);
        }
        case KITE_SCENE_TEXTURE_BASE_COLOR: {
            float4 gb0 = filtered
                ? u_PPGBuffer0.SampleLevel(u_PPLinearClamp, clampedUV, 0.0)
                : u_PPGBuffer0.SampleLevel(u_PPPointClamp, clampedUV, 0.0);
            return float4(gb0.rgb, 1.0);
        }
        case KITE_SCENE_TEXTURE_ROUGHNESS: {
            float4 gb1 = u_PPGBuffer1.SampleLevel(u_PPPointClamp, clampedUV, 0.0);
            return float4(gb1.z, gb1.z, gb1.z, 1.0);
        }
        case KITE_SCENE_TEXTURE_METALLIC: {
            float4 gb1 = u_PPGBuffer1.SampleLevel(u_PPPointClamp, clampedUV, 0.0);
            return float4(gb1.w, gb1.w, gb1.w, 1.0);
        }
        case KITE_SCENE_TEXTURE_SHADING_MODEL: {
            float4 gb2 = u_PPGBuffer2.SampleLevel(u_PPPointClamp, clampedUV, 0.0);
            uint modelID = 0u;
            uint flags = 0u;
            KiteUnpackGBufferShadingMeta(gb2.x, modelID, flags);
            return float4(float(modelID), float(modelID) / 31.0, float(flags), 1.0);
        }
        case KITE_SCENE_TEXTURE_VELOCITY: {
            float2 vel = u_PPVelocity.SampleLevel(u_PPPointClamp, clampedUV, 0.0);
            return float4(vel, 0.0, 1.0);
        }
        case KITE_SCENE_TEXTURE_CUSTOM_DEPTH: {
            float rawCD = u_PPCustomDepth.SampleLevel(u_PPPointClamp, clampedUV, 0.0).r;
            float linCD = KiteLinearizeSceneDepthFromNearFar(rawCD, u_ProjParams.x, u_ProjParams.y, u_ProjParams.z > 0.5);
            return float4(linCD, rawCD, 0.0, 1.0);
        }
        case KITE_SCENE_TEXTURE_CUSTOM_STENCIL: {
            int3 coord = KiteSceneTextureLoadCoord(clampedUV, u_InternalSizeAndInvSize.xy);
            uint stencil = u_PPCustomStencil.Load(coord).r;
            return float4(float(stencil), float(stencil) / 255.0, 0.0, 1.0);
        }
        default:
            return float4(0.0, 0.0, 0.0, 0.0);
    }
}

// @KITE_GRAPH_DECLARATIONS@

// @KITE_GRAPH_POST_PROCESS_FUNCTION@

struct VSOutput {
    float4 PositionCS : SV_Position;
    float2 TexCoord   : TEXCOORD0;
};

VSOutput VSMain(uint vertexID : SV_VertexID) {
    VSOutput output;
    float2 uv = float2((vertexID << 1) & 2, vertexID & 2);
    output.TexCoord = uv;
    output.PositionCS = float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    return output;
}

float3 KiteReconstructWorldPosition(float2 uv, float rawDepth) {
    float2 ndcXY = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
    float4 clipPos = float4(ndcXY, rawDepth, 1.0);
    float4 worldH = mul(u_InvViewProjection, clipPos);
    float invW = (abs(worldH.w) > 1e-6) ? (1.0 / worldH.w) : 1.0;
    return worldH.xyz * invW;
}

float4 PSMain(VSOutput input) : SV_Target {
    const float2 uv = saturate(input.TexCoord);
    const float4 input0 = u_PPInput0.SampleLevel(u_PPLinearClamp, uv, 0.0);

    g_KiteGraphTime = u_CameraPosAndTime.w;
    g_KiteGraphCameraPos = u_CameraPosAndTime.xyz;
    g_KiteGraphSunDir = u_SunDirAndFar.xyz;
    g_KiteGraphUV1 = uv;
    g_KiteGraphUV2 = uv;
    g_KiteGraphUV3 = uv;
    g_KiteGraphScreenPos = float4(uv, input.PositionCS.xy);

    float rawDepth = u_ProjParams.z > 0.5 ? 0.0 : 1.0;
    if (KiteIsSceneTextureAvailable(KITE_SCENE_TEXTURE_SCENE_DEPTH)) {
        rawDepth = u_PPSceneDepth.SampleLevel(u_PPPointClamp, uv, 0.0).r;
    }
    const float linearDepth = KiteLinearizeSceneDepthFromNearFar(rawDepth, u_ProjParams.x, u_ProjParams.y, u_ProjParams.z > 0.5);
    g_KiteGraphSceneDepth = linearDepth;
    g_KiteGraphPixelDepth = linearDepth;
    g_KiteGraphWorldPos = KiteReconstructWorldPosition(uv, rawDepth);
    g_KiteGraphViewDir = normalize(g_KiteGraphCameraPos - g_KiteGraphWorldPos);

    if (KiteIsSceneTextureAvailable(KITE_SCENE_TEXTURE_WORLD_NORMAL)) {
        g_KiteGraphWorldNormal = KiteSampleSceneTexture(KITE_SCENE_TEXTURE_WORLD_NORMAL, uv, false).xyz;
    } else {
        g_KiteGraphWorldNormal = float3(0.0, 1.0, 0.0);
    }

    float3 evaluatedEmissive = input0.rgb;
    float evaluatedOpacity = 1.0;
    KiteEvaluateMaterialPostProcess(uv, evaluatedEmissive, evaluatedOpacity);

    const float volumeBlend = saturate(asfloat(u_PostProcessPush.x));
    const float finalBlend = saturate(volumeBlend * saturate(evaluatedOpacity));
    const bool forceOpaqueAlpha = (u_PostProcessPush.z & KITE_PP_FLAG_FORCE_ALPHA_OPAQUE) != 0u;

    float3 blendedColor = lerp(input0.rgb, evaluatedEmissive, finalBlend);
    float outAlpha = forceOpaqueAlpha ? 1.0 : input0.a;
    return float4(blendedColor, outAlpha);
}
