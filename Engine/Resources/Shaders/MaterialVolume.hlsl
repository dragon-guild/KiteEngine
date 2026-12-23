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
// MaterialVolume.hlsl - Domain "Volume" Compute Shader Template
// Dual-compiled HLSL 2021 (DXIL 6.0 & SPIR-V 1.3) for M53 S24.
// Evaluates a LocalFogVolumeComponent MaterialGraph inline inside the existing
// FogInject pass into FroxelScattering (RWTexture3D<float4>).
//
// Descriptor contract (zero Vulkan -fvk-b/t/s collision):
//   Root CBVs (space0): b0 = VolumetricFogConstants, b2 = MultiLightBuffer, b3 = LocalFogVolumeEvalCB
//   Set 0 (space2): u0 = u_FroxelOutput (rgba16f), u1 = u_FroxelVolumeCount (r32ui), u2 = g_LocalFogTelemetry
//   Set 1 (space9): Standard bindless Material/ParamHeap/Textures/Samplers
// =============================================================================

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#include "KiteDepthCommon.hlsli"

cbuffer VolumetricFogConstants : register(b0, space0) {
    float4x4 u_InvView;
    float4x4 u_InvProjection;
    float4   u_ScreenSize;
    float4   u_SunDirectionIntensity;
    float4   u_SunRadiance;
    float4   u_FogParams;
    float4   u_FogAlbedo;
    float4   u_FroxelGridParams;
    float4   u_AmbientRadiance;
    float4   u_FroxelDepthParams;
    float4x4 u_PrevViewProjection;
    float4   u_PrevViewDepthRow;
    float4   u_TemporalParams;
    float4   u_CloudShadowParams;
    float4   u_AerialExtraParams;
};

struct FogDirectionalSunLight {
    float4 DirectionAndIlluminance;
    float4 ColorAndAmbient;
    float4 AmbientColor;
    float4 ShadowParams;
};

struct FogPointLightData {
    float4 PositionAndRadius;
    float4 ColorAndIntensity;
    float4 Params;
    float4 Reserved;
};

struct FogSpotLightData {
    float4 PositionAndRange;
    float4 DirectionAndIntensity;
    float4 ColorAndInnerAngle;
    float4 AngleParams;
};

struct FogRectLightData {
    float4 PositionAndWidth;
    float4 DirectionAndHeight;
    float4 UpAndRange;
    float4 ColorAndIntensity;
};

cbuffer MultiLightBuffer : register(b2, space0) {
    FogDirectionalSunLight u_SunLight;
    uint4                  u_LightCounts;
    float4                 u_CameraPosExposure;
    float4                 u_LightReserved[2];
    FogPointLightData      u_PointLights[16];
    FogSpotLightData       u_SpotLights[16];
    FogRectLightData       u_RectLights[2];
    uint4                  u_SunLightChannelAndCookie;
    uint4                  u_RectLightChannelAndCookie[2];
    uint4                  u_ExtendedLightPadding[13];
};

cbuffer LocalFogVolumeEvalCB : register(b3, space0) {
    float4x4 u_WorldToLocal;
    float4   u_VolumeColorAndIntensity;     // xyz = Tint, w = Intensity
    float4   u_VolumeShapeParams;           // x = Shape (0=Box,1=Sphere), y = Density, z = EdgeSoftness, w = AnisotropyG
    float4   u_VolumeGridMinAndParamBase;   // xyz = froxel min coord, w = asfloat(paramBaseByteOffset)
    float4   u_VolumeGridMaxAndTime;        // xyz = froxel max coord (exclusive), w = TimeSeconds
    float4   u_VolumeEmissiveScaleAndFlags; // x = EmissiveScale, y = MaxVolumesPerFroxel, z = reserved, w = reserved
    float4   u_VolumePadding[7];
};

#if defined(__spirv__)
[[vk::image_format("rgba16f")]]
#endif
RWTexture3D<float4> u_FroxelOutput      : register(u0, space2);
#if defined(__spirv__)
[[vk::image_format("r32ui")]]
#endif
RWTexture3D<uint>   u_FroxelVolumeCount : register(u1, space2);
RWStructuredBuffer<uint> g_LocalFogTelemetry : register(u2, space2);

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
static float4 g_KiteGraphObjectBounds    = float4(1.0, 1.0, 1.0, 1.7320508);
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

float4 KiteGetInstanceCustomData(uint vecIdx) {
    return float4(0.0, 0.0, 0.0, 0.0);
}

static const float VOLUME_LOCAL_INTENSITY_SCALE = 0.05;

float3 VolReconstructViewPos(float2 uv, float depth) {
    float4 clip = float4(uv.x * 2.0 - 1.0, (1.0 - uv.y) * 2.0 - 1.0, depth, 1.0);
    float4 viewPos = mul(u_InvProjection, clip);
    return viewPos.xyz / max(abs(viewPos.w), 1e-6);
}

void VolReconstructWorldRay(float2 uv, out float3 originWS, out float3 directionPerUnitZ) {
    float3 viewPos = VolReconstructViewPos(uv, 0.5);
    bool orthographic = u_FroxelGridParams.w > 0.5;
    float3 originView = orthographic ? float3(viewPos.xy, 0.0) : float3(0.0, 0.0, 0.0);
    float3 directionView = orthographic ? float3(0.0, 0.0, -1.0) : viewPos / max(-viewPos.z, 1e-6);
    originWS = mul(u_InvView, float4(originView, 1.0)).xyz;
    directionPerUnitZ = mul((float3x3)u_InvView, directionView);
}

float VolSliceDepth(float slicePosition, float sliceCount) {
    return u_FroxelDepthParams.y * exp(u_FroxelDepthParams.x * (slicePosition / max(sliceCount, 1.0)));
}

float VolHenyeyGreenstein(float cosTheta, float g) {
    float cg = clamp(g, -0.95, 0.95);
    float c = clamp(cosTheta, -1.0, 1.0);
    float g2 = cg * cg;
    float denom = max(1.0 + g2 - 2.0 * cg * c, 1e-6);
    return (1.0 - g2) / (4.0 * float(M_PI) * denom * sqrt(denom));
}

// @KITE_GRAPH_DECLARATIONS@

// @KITE_GRAPH_VOLUME_FUNCTION@

[numthreads(4, 4, 4)]
void CSMain(uint3 dtid : SV_DispatchThreadID) {
    uint3 gridMin = uint3(max(u_VolumeGridMinAndParamBase.xyz, 0.0));
    uint3 gridMax = uint3(max(u_VolumeGridMaxAndTime.xyz, 0.0));
    uint3 froxelCoord = gridMin + dtid;
    uint3 gridDims = uint3(max(u_FroxelGridParams.xyz, 1.0));
    if (froxelCoord.x >= gridMax.x || froxelCoord.y >= gridMax.y || froxelCoord.z >= gridMax.z ||
        froxelCoord.x >= gridDims.x || froxelCoord.y >= gridDims.y || froxelCoord.z >= gridDims.z) {
        return;
    }

    float2 uv = (float2(froxelCoord.xy) + 0.5) / u_FroxelGridParams.xy;
    float3 originWS, dirPerUnitZ;
    VolReconstructWorldRay(uv, originWS, dirPerUnitZ);
    float viewZ = VolSliceDepth(float(froxelCoord.z) + 0.5, u_FroxelGridParams.z);
    float3 worldPos = originWS + dirPerUnitZ * viewZ;

    float3 localPos = mul(u_WorldToLocal, float4(worldPos, 1.0)).xyz;
    float edgeSoftness = clamp(u_VolumeShapeParams.z, 0.0, 1.0);
    float shapeDist = (u_VolumeShapeParams.x > 0.5)
        ? length(localPos)
        : max(abs(localPos.x), max(abs(localPos.y), abs(localPos.z)));
    if (shapeDist > 1.0) {
        return;
    }
    float edgeMask = (edgeSoftness > 1e-4)
        ? smoothstep(1.0, max(1.0 - edgeSoftness, 0.0), shapeDist)
        : 1.0;
    if (edgeMask <= 1e-4) {
        return;
    }

    uint prevCount = 0u;
    InterlockedAdd(u_FroxelVolumeCount[froxelCoord], 1u, prevCount);
    uint cap = max(uint(u_VolumeEmissiveScaleAndFlags.y), 1u);
    if (prevCount >= cap) {
        InterlockedAdd(g_LocalFogTelemetry[1], 1u);
        return;
    }
    InterlockedAdd(g_LocalFogTelemetry[0], 1u);

    float3 localUVW = saturate(localPos * 0.5 + 0.5);
    float3 viewDir = KiteSafeNormal(dirPerUnitZ, float3(0.0, 0.0, -1.0));
    g_KiteGraphWorldPos = worldPos;
    g_KiteGraphLocalPos = localPos;
    g_KiteGraphUV1 = localUVW.xy;
    g_KiteGraphTime = u_VolumeGridMaxAndTime.w;
    g_KiteGraphCameraPos = originWS;
    g_KiteGraphViewDir = -viewDir;
    g_KiteGraphSunDir = u_SunDirectionIntensity.xyz;
    g_KiteGraphPixelDepth = viewZ;

    float3 matAlbedo = float3(1.0, 1.0, 1.0);
    float  matExtinction = 1.0;
    float3 matEmissive = float3(0.0, 0.0, 0.0);
    uint paramBase = asuint(u_VolumeGridMinAndParamBase.w);
    KiteEvaluateMaterialVolume(worldPos, localUVW, paramBase, matAlbedo, matExtinction, matEmissive);

    float density = max(u_VolumeShapeParams.y * u_VolumeColorAndIntensity.w, 0.0) * edgeMask;
    float extinction = max(matExtinction * density, 0.0);
    float3 albedo = saturate(matAlbedo * u_VolumeColorAndIntensity.rgb);
    float g = clamp(u_VolumeShapeParams.w, -0.95, 0.95);

    float3 inscatter = float3(0.0, 0.0, 0.0);
    if (extinction > 0.0) {
        inscatter += u_AmbientRadiance.rgb * albedo * extinction;
        if (u_SunDirectionIntensity.w > 0.5) {
            float phase = VolHenyeyGreenstein(dot(viewDir, u_SunDirectionIntensity.xyz), g);
            inscatter += u_SunRadiance.rgb * albedo * extinction * phase;
        }
        uint numPoints = min(u_LightCounts.x, 16u);
        for (uint pi = 0u; pi < numPoints; ++pi) {
            FogPointLightData pl = u_PointLights[pi];
            float3 toL = pl.PositionAndRadius.xyz - worldPos;
            float distSq = dot(toL, toL);
            float radius = max(pl.PositionAndRadius.w, 1e-3);
            if (distSq < radius * radius) {
                float dist = sqrt(max(distSq, 1e-6));
                float atten = saturate(1.0 - dist / radius);
                atten = (atten * atten) / max(distSq, 1.0);
                float phase = VolHenyeyGreenstein(dot(viewDir, toL / dist), g);
                inscatter += pl.ColorAndIntensity.rgb * (pl.ColorAndIntensity.w * VOLUME_LOCAL_INTENSITY_SCALE * atten * phase) * albedo * extinction;
            }
        }
        uint numSpots = min(u_LightCounts.y, 16u);
        for (uint si = 0u; si < numSpots; ++si) {
            FogSpotLightData sl = u_SpotLights[si];
            float3 toL = sl.PositionAndRange.xyz - worldPos;
            float distSq = dot(toL, toL);
            float range = max(sl.PositionAndRange.w, 1e-3);
            if (distSq < range * range) {
                float dist = sqrt(max(distSq, 1e-6));
                float3 L = toL / dist;
                float cosAngle = dot(-L, KiteSafeNormal(sl.DirectionAndIntensity.xyz, float3(0.0, -1.0, 0.0)));
                float cosOuter = sl.AngleParams.x;
                float cosInner = sl.ColorAndInnerAngle.w;
                float spotAtten = saturate((cosAngle - cosOuter) / max(cosInner - cosOuter, 1e-4));
                float atten = saturate(1.0 - dist / range);
                atten = (atten * atten * spotAtten) / max(distSq, 1.0);
                float phase = VolHenyeyGreenstein(dot(viewDir, L), g);
                inscatter += sl.ColorAndInnerAngle.rgb * (sl.DirectionAndIntensity.w * VOLUME_LOCAL_INTENSITY_SCALE * atten * phase) * albedo * extinction;
            }
        }
    }

    inscatter += max(matEmissive, float3(0.0, 0.0, 0.0)) * max(u_VolumeEmissiveScaleAndFlags.x, 0.0) * edgeMask;

    float4 prev = u_FroxelOutput[froxelCoord];
    u_FroxelOutput[froxelCoord] = float4(
        min(prev.rgb + inscatter, float3(65504.0, 65504.0, 65504.0)),
        min(prev.a + extinction, 65504.0));
}
