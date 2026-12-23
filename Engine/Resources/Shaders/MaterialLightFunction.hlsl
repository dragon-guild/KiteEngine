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
// MaterialLightFunction.hlsl - Domain "LightFunction" Compute Shader Template
// Dual-compiled HLSL 2021 (DXIL 6.0 & SPIR-V 1.3) for M53 S22.
// Evaluates a LightFunction MaterialGraph into a 512x512 RGBA16F slot sampled
// downstream via the existing bindless light cookie path.
//
// Descriptor contract (zero Vulkan -fvk-b/t/s collision):
//   Root constants (16 B): [[vk::push_constant]] (SPIR-V) / b9, space0 (DXIL)
//   Root CBV: b0, space0 (LightFunctionEvalCB)
//   Set 0 (space2): u0 (RWTexture2D<float4> out_LightFunctionSlot)
//   Set 1 (space9): Standard bindless Material/ParamHeap/Textures/Samplers
// =============================================================================

#include "KiteDepthCommon.hlsli"

cbuffer LightFunctionEvalCB : register(b0, space0) {
    float4 u_LightPosAndScale;    // xyz = LightPosWS, w = CookieScale (Dir) or Range (Spot/Point)
    float4 u_LightDirAndCosOuter; // xyz = LightDirWS, w = CosOuter
    float4 u_LightRightAndTime;   // xyz = LightRightWS, w = TimeSeconds
    float4 u_LightUpAndTanOuter;  // xyz = LightUpWS, w = TanOuter
};

#if defined(__spirv__)
struct LightFunctionPushConstants_t {
    uint4 Params; // x = ParamByteOffset, y = LightKind (0=Spot,1=Dir,2=Point), z = SlotResolution, w = Flags
};
[[vk::push_constant]] LightFunctionPushConstants_t LightFunctionPushConstants;
#define u_LightFuncPush (LightFunctionPushConstants.Params)
#else
cbuffer LightFunctionPushBuffer : register(b9, space0) {
    uint4 u_LightFuncPush;
};
#endif

#if defined(__spirv__)
[[vk::image_format("rgba16f")]]
#endif
RWTexture2D<float4> out_LightFunctionSlot : register(u0, space2);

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

#ifndef KITE_SAFE_NORMAL_DEFINED
#define KITE_SAFE_NORMAL_DEFINED 1
float3 KiteSafeNormal(float3 value, float3 fallback) {
    return dot(value, value) > 1e-12 ? normalize(value) : fallback;
}
#endif

#ifndef KITE_GRAPH_SURFACE_ABI_DEFINED
#define KITE_GRAPH_SURFACE_ABI_DEFINED 1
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
#endif

static float3 g_KiteGraphWorldNormal     = float3(0.0, 1.0, 0.0);
static float3 g_KiteGraphWorldNormalDX   = float3(0.0, 0.0, 0.0);
static float3 g_KiteGraphWorldNormalDY   = float3(0.0, 0.0, 0.0);
static float4 g_KiteGraphWorldTangent    = float4(1.0, 0.0, 0.0, 1.0);
static float3 g_KiteGraphViewDir         = float3(0.0, 0.0, 1.0);
static float  g_KiteGraphTime            = 0.0;
static float3 g_KiteGraphWorldPos        = float3(0.0, 0.0, 0.0);
static float3 g_KiteGraphLocalPos        = float3(0.0, 0.0, 0.0);
static float3 g_KiteGraphLocalPosDX      = float3(0.0, 0.0, 0.0);
static float3 g_KiteGraphLocalPosDY      = float3(0.0, 0.0, 0.0);
static float3 g_KiteGraphWorldPosDX      = float3(0.0, 0.0, 0.0);
static float3 g_KiteGraphWorldPosDY      = float3(0.0, 0.0, 0.0);
static float4 g_KiteGraphVertexColor     = float4(1.0, 1.0, 1.0, 1.0);
static float4 g_KiteGraphVertexColorDX   = float4(0.0, 0.0, 0.0, 0.0);
static float4 g_KiteGraphVertexColorDY   = float4(0.0, 0.0, 0.0, 0.0);
static float2 g_KiteGraphUV1             = float2(0.0, 0.0);
static float2 g_KiteGraphUV1DX           = float2(0.0, 0.0);
static float2 g_KiteGraphUV1DY           = float2(0.0, 0.0);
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
static float4 g_KiteGraphScreenPosDX     = float4(0.0, 0.0, 0.0, 0.0);
static float4 g_KiteGraphScreenPosDY     = float4(0.0, 0.0, 0.0, 0.0);
static float  g_KiteGraphSceneDepth      = 0.0;
static float  g_KiteGraphPixelDepth      = 0.0;
static float  g_KiteGraphPixelDepthDX    = 0.0;
static float  g_KiteGraphPixelDepthDY    = 0.0;
static float  g_KiteGraphIsFrontFace     = 1.0;
static float3 g_KiteGraphSunDir          = float3(0.45, 0.85, 0.25);
static float3 g_KiteGraphLightVector     = float3(0.0, 0.0, 1.0);
static float2 g_KiteGraphLightUV         = float2(0.5, 0.5);

float4 KiteGetInstanceCustomData(uint vecIdx) {
    return float4(0.0, 0.0, 0.0, 0.0);
}

// @KITE_GRAPH_DECLARATIONS@

// @KITE_GRAPH_LIGHT_FUNCTION@

[numthreads(8, 8, 1)]
void CSMain(uint3 dtid : SV_DispatchThreadID) {
    uint slotRes = max(u_LightFuncPush.z, 1u);
    if (dtid.x >= slotRes || dtid.y >= slotRes) {
        return;
    }

    float rcpRes = 1.0 / float(slotRes);
    float2 uv = (float2(dtid.xy) + 0.5) * rcpRes;
    uint lightKind = u_LightFuncPush.y;

    float3 lightPos = u_LightPosAndScale.xyz;
    float  scale = u_LightPosAndScale.w;
    float3 dir = KiteSafeNormal(u_LightDirAndCosOuter.xyz, float3(0.0, -1.0, 0.0));
    float3 right = KiteSafeNormal(u_LightRightAndTime.xyz, float3(1.0, 0.0, 0.0));
    float3 up = KiteSafeNormal(u_LightUpAndTanOuter.xyz, float3(0.0, 1.0, 0.0));
    float  tanOuter = max(u_LightUpAndTanOuter.w, 1e-4);

    float3 lightVec = float3(0.0, 0.0, 1.0);
    float3 worldPos = float3(0.0, 0.0, 0.0);

    if (lightKind == 0u) {
        // Spot: projective UV matching KiteSampleSpotCookie
        float2 proj = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
        lightVec = normalize(float3(proj.x * tanOuter, proj.y * tanOuter, 1.0));
        float3 emitWS = normalize(right * (proj.x * tanOuter) + up * (proj.y * tanOuter) + dir);
        worldPos = lightPos + emitWS * max(scale * 0.5, 1.0);
    } else if (lightKind == 1u) {
        // Directional: tiled world-plane UV matching KiteSampleDirectionalCookie
        float2 planeXY = (uv - 0.5) * max(scale, 0.05);
        worldPos = right * planeXY.x - up * planeXY.y;
        lightVec = normalize(float3(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 1.0));
    } else {
        // Point: octahedral decode matching KiteOctEncodeLightDir / KiteSamplePointCookie
        float2 oct = uv * 2.0 - 1.0;
        float3 v = float3(oct.x, oct.y, 1.0 - abs(oct.x) - abs(oct.y));
        if (v.z < 0.0) {
            v.xy = (1.0 - abs(v.yx)) * float2((v.x >= 0.0) ? 1.0 : -1.0, (v.y >= 0.0) ? 1.0 : -1.0);
        }
        float3 emitWS = KiteSafeNormal(v, float3(0.0, -1.0, 0.0));
        lightVec = emitWS;
        worldPos = lightPos + emitWS * max(scale * 0.5, 1.0);
    }

    g_KiteGraphTime = u_LightRightAndTime.w;
    g_KiteGraphLightVector = lightVec;
    g_KiteGraphLightUV = uv;
    g_KiteGraphUV1 = uv;
    g_KiteGraphWorldPos = worldPos;
    g_KiteGraphLocalPos = lightVec;
    g_KiteGraphObjectPos = lightPos;
    g_KiteGraphWorldNormal = -dir;
    g_KiteGraphViewDir = -lightVec;
    g_KiteGraphSunDir = -dir;

    float2 uvDx = float2(rcpRes, 0.0);
    float2 uvDy = float2(0.0, -rcpRes);
    float3 rgb = KiteEvaluateMaterialLightFunction(uv, uvDx, uvDy, u_LightFuncPush.x);
    out_LightFunctionSlot[int2(dtid.xy)] = float4(clamp(rgb, 0.0, 64.0), 1.0);
}
