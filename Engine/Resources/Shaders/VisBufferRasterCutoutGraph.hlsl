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
// VisBufferRasterCutoutGraph.hlsl
// MaterialGraph Cutout Fragment Shader for Visibility Buffer (Indirect & Mesh)
// Dual-compiled HLSL 2021 (DXIL & SPIR-V) reusing m_CutoutRasterLayout /
// m_CutoutMeshRasterLayout (< 64 D3D12 root DWORDs).
// =============================================================================

#include "GPUInstanceCommon.hlsli"

struct VisRasterPushConstants {
    uint DrawRecordIndex;
    uint ModeFlags;
    uint PackedViewport;
    uint PackedCullState;
};

#if defined(__spirv__)
[[vk::push_constant]]
VisRasterPushConstants u_VisRasterPush;
#else
cbuffer VisRasterPushConstantsBuffer : register(b0, space0) {
    VisRasterPushConstants u_VisRasterPush;
};
#endif

cbuffer VisRasterCameraConstants : register(b1, space0) {
    float4x4 u_ViewProjection;
    float4   u_CameraPos;
    float4   u_TimeParams;
};

struct VisDrawRecord {
    uint InstanceIndex;
    uint ClusterIndex;
    uint BaseIndex;
    int  BaseVertex;
    uint MaterialIndex;
    uint MaterialFlags;
    uint PartitionID;
    uint GeometryGeneration;
};

StructuredBuffer<GPUInstanceData> g_Instances : register(t0, space8);
#ifndef KITE_VIS_MESH_SHADER
StructuredBuffer<VisDrawRecord> g_VisDrawRecords : register(t1, space8);
#endif

struct GPUBindlessMaterialRecord {
    float4 BaseColor;
    float4 SecondaryColor;
    float4 PBRParams;
    float4 UVAndCoat;
    float4 ExtraMaterial;
    float4 SheenAndSSS; // w = AlphaCutoff on Cutout materials
    uint4  TextureIndices0;
    uint4  TextureIndices1AndMeta; // x = ParamByteOffset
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

StructuredBuffer<GPUBindlessMaterialRecord> g_BindlessMaterials    : register(t0, space9);
ByteAddressBuffer                           g_MaterialGraphParamHeap : register(t1, space9);
TextureCube                                 g_BindlessTexturesCube[KITE_BINDLESS_CUBE_CAPACITY]        : register(t16, space9);
Texture2DArray                              g_BindlessTextures2DArray[KITE_BINDLESS_TEX2DARRAY_CAPACITY] : register(t512, space9);
Texture3D                                   g_BindlessTextures3D[KITE_BINDLESS_TEX3D_CAPACITY]         : register(t1024, space9);
Texture2D                                   g_BindlessTextures2D[]   : register(t2048, space9);
SamplerState                                g_BindlessSamplers[]     : register(s2600, space9);

#include "MaterialCollectionBindless.hlsli"
#include "WindCommon.hlsli"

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
static float3 g_KiteGraphWorldPosDX = float3(0.0, 0.0, 0.0);
static float3 g_KiteGraphWorldPosDY = float3(0.0, 0.0, 0.0);
static float3 g_KiteGraphLocalPos = float3(0.0, 0.0, 0.0);
static float3 g_KiteGraphLocalPosDX = float3(0.0, 0.0, 0.0);
static float3 g_KiteGraphLocalPosDY = float3(0.0, 0.0, 0.0);
static float3 g_KiteGraphCameraPos = float3(0.0, 0.0, 0.0);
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
static float3 g_KiteGraphObjectPos = float3(0.0, 0.0, 0.0);
static float4 g_KiteGraphObjectBounds = float4(1.0, 1.0, 1.0, 1.0);
static float  g_KiteGraphInstanceRandom = 0.0;
static float4 g_KiteGraphGroundColorTint = float4(1.0, 1.0, 1.0, 1.0);
static float4 g_KiteGraphScreenPos = float4(0.0, 0.0, 0.0, 0.0);
static float4 g_KiteGraphScreenPosDX = float4(0.0, 0.0, 0.0, 0.0);
static float4 g_KiteGraphScreenPosDY = float4(0.0, 0.0, 0.0, 0.0);
static float  g_KiteGraphSceneDepth = 0.0;
static float  g_KiteGraphPixelDepth = 0.0;
static float  g_KiteGraphPixelDepthDX = 0.0;
static float  g_KiteGraphPixelDepthDY = 0.0;
static float  g_KiteGraphIsFrontFace = 1.0;

// @KITE_GRAPH_DECLARATIONS@
// @KITE_GRAPH_FUNCTION@

#ifdef KITE_VIS_MESH_SHADER

struct MeshPSInput {
    float4 PositionCS : SV_Position;
    float2 TexCoord   : TEXCOORD1;
};

struct MeshPrimPSIn {
#if defined(__spirv__)
    [[vk::ext_extension("SPV_EXT_mesh_shader")]]
    [[vk::ext_capability(5283)]]
    [[vk::ext_decorate(5271)]]
#endif
    nointerpolation uint VisID         : TEXCOORD0;
#if defined(__spirv__)
    [[vk::ext_extension("SPV_EXT_mesh_shader")]]
    [[vk::ext_capability(5283)]]
    [[vk::ext_decorate(5271)]]
#endif
    nointerpolation uint MaterialIndex : TEXCOORD2;
};

uint PSMeshMain(MeshPSInput input, MeshPrimPSIn prim, bool isFrontFace : SV_IsFrontFace) : SV_Target0 {
    GPUBindlessMaterialRecord mat = g_BindlessMaterials[prim.MaterialIndex];
    g_KiteGraphTime = u_TimeParams.x;
    g_KiteGraphCameraPos = u_CameraPos.xyz;
    g_KiteGraphScreenPos = float4(input.PositionCS.xy / max(float2(1280.0, 720.0), float2(1.0, 1.0)), input.PositionCS.xy);
    g_KiteGraphScreenPosDX = ddx(g_KiteGraphScreenPos);
    g_KiteGraphScreenPosDY = ddy(g_KiteGraphScreenPos);
    g_KiteGraphPixelDepth = max(input.PositionCS.w, 1e-4);
    g_KiteGraphPixelDepthDX = ddx(g_KiteGraphPixelDepth);
    g_KiteGraphPixelDepthDY = ddy(g_KiteGraphPixelDepth);
    g_KiteGraphSceneDepth = g_KiteGraphPixelDepth;
    g_KiteGraphIsFrontFace = isFrontFace ? 1.0 : 0.0;
    g_KiteGraphUV1 = input.TexCoord;
    float2 uvDx = ddx(input.TexCoord);
    float2 uvDy = ddy(input.TexCoord);
    g_KiteGraphUV1DX = uvDx;
    g_KiteGraphUV1DY = uvDy;
    MaterialSurface surf = KiteEvaluateMaterialCompute(input.TexCoord, uvDx, uvDy, mat.TextureIndices1AndMeta.x);
    if (surf.Opacity < saturate(mat.SheenAndSSS.w)) {
        discard;
    }
    return prim.VisID;
}

#else

struct PSInput {
    float4 PositionCS      : SV_Position;
    nointerpolation uint DrawRecordIndex : TEXCOORD0;
    float2 TexCoord        : TEXCOORD1;
};

struct PSOutput {
    uint VisID : SV_Target0;
};

PSOutput PSMain(PSInput input, uint primitiveID : SV_PrimitiveID, bool isFrontFace : SV_IsFrontFace) {
    VisDrawRecord rec = g_VisDrawRecords[input.DrawRecordIndex];
    GPUInstanceData inst = g_Instances[rec.InstanceIndex];
    GPUBindlessMaterialRecord mat = g_BindlessMaterials[rec.MaterialIndex];
    g_KiteGraphTime = u_TimeParams.x;
    g_KiteGraphCameraPos = u_CameraPos.xyz;
    g_KiteGraphObjectPos = inst.WorldCol3.xyz;
    g_KiteGraphObjectBounds = float4((inst.LocalBoundsMaxAndPad.xyz - inst.LocalBoundsMinAndScale.xyz) * 0.5, max(inst.WorldBoundsSphere.w, 0.001));
    g_KiteGraphScreenPos = float4(input.PositionCS.xy / max(float2(1280.0, 720.0), float2(1.0, 1.0)), input.PositionCS.xy);
    g_KiteGraphScreenPosDX = ddx(g_KiteGraphScreenPos);
    g_KiteGraphScreenPosDY = ddy(g_KiteGraphScreenPos);
    g_KiteGraphPixelDepth = max(input.PositionCS.w, 1e-4);
    g_KiteGraphPixelDepthDX = ddx(g_KiteGraphPixelDepth);
    g_KiteGraphPixelDepthDY = ddy(g_KiteGraphPixelDepth);
    g_KiteGraphSceneDepth = g_KiteGraphPixelDepth;
    g_KiteGraphIsFrontFace = isFrontFace ? 1.0 : 0.0;
    g_KiteGraphUV1 = input.TexCoord;
    float2 uvDx = ddx(input.TexCoord);
    float2 uvDy = ddy(input.TexCoord);
    g_KiteGraphUV1DX = uvDx;
    g_KiteGraphUV1DY = uvDy;
    MaterialSurface surf = KiteEvaluateMaterialCompute(input.TexCoord, uvDx, uvDy, mat.TextureIndices1AndMeta.x);
    if (surf.Opacity < saturate(mat.SheenAndSSS.w)) {
        discard;
    }
    PSOutput o;
    o.VisID = ((input.DrawRecordIndex + 1u) << 7u) | (primitiveID & 0x7Fu);
    return o;
}

#endif
