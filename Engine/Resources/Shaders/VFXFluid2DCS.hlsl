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
// Kite Engine - VFXFluid2DCS.hlsl (M69-C0)
// Opt-in 2D Eulerian grid fluid solver (128x128 / 256x256 ping-pong).
// Entry points: CSFluidSplat, CSFluidVorticity, CSFluidDivergence,
//               CSFluidJacobiPressure, CSFluidSubtractGradient, CSFluidAdvect
// =============================================================================

cbuffer VFXFluid2DParams : register(b0, space0) {
    float4 u_GridAndDt;      // x = resX, y = resY, z = invResX, w = invResY
    float4 u_SimParams;      // x = dt, y = dissipation, z = vorticityStrength, w = velocityDissipation
    float4 u_SplatPosAndRad; // xy = splatUV, z = radius, w = splatEnabled
    float4 u_SplatForceCol;  // xy = force, z = density, w = pad
    float4 u_Padding[12];
};

Texture2D<float4>   u_SrcVel      : register(t0, space1);
Texture2D<float4>   u_SrcDensity  : register(t1, space1);
Texture2D<float>    u_SrcScalarA  : register(t2, space1); // pressure or curl
Texture2D<float>    u_SrcScalarB  : register(t3, space1); // divergence

[[vk::image_format("rgba16f")]]
RWTexture2D<float4> u_DstVel      : register(u4, space1);
[[vk::image_format("rgba16f")]]
RWTexture2D<float4> u_DstDensity  : register(u5, space1);
[[vk::image_format("r32f")]]
RWTexture2D<float>  u_DstScalar   : register(u6, space1);

SamplerState        u_LinearClamp : register(s0, space1);

int2 ClampCoord(int2 c) {
    const int2 maxC = int2((int)u_GridAndDt.x - 1, (int)u_GridAndDt.y - 1);
    return clamp(c, int2(0, 0), maxC);
}

[numthreads(8, 8, 1)]
void CSFluidSplat(uint3 dtid : SV_DispatchThreadID) {
    const int2 res = int2((int)u_GridAndDt.x, (int)u_GridAndDt.y);
    if ((int)dtid.x >= res.x || (int)dtid.y >= res.y) return;

    const int2 c = int2(dtid.xy);
    const float2 uv = (float2(c) + 0.5f) * u_GridAndDt.zw;
    float2 vel = u_SrcVel.Load(int3(c, 0)).xy;
    float4 dens = u_SrcDensity.Load(int3(c, 0));

    if (u_SplatPosAndRad.w > 0.5f) {
        const float2 d = uv - u_SplatPosAndRad.xy;
        const float r = max(0.005f, u_SplatPosAndRad.z);
        const float falloff = exp(-dot(d, d) / (r * r));
        vel += u_SplatForceCol.xy * falloff;
        dens.rgb += float3(u_SplatForceCol.z, u_SplatForceCol.z * 0.7f, u_SplatForceCol.z * 0.4f) * falloff;
        dens.a = saturate(dens.a + u_SplatForceCol.z * falloff);
    }

    u_DstVel[c] = float4(vel, 0.0f, 0.0f);
    u_DstDensity[c] = dens;
}

[numthreads(8, 8, 1)]
void CSFluidVorticity(uint3 dtid : SV_DispatchThreadID) {
    const int2 res = int2((int)u_GridAndDt.x, (int)u_GridAndDt.y);
    if ((int)dtid.x >= res.x || (int)dtid.y >= res.y) return;

    const int2 c = int2(dtid.xy);
    const float2 vL = u_SrcVel.Load(int3(ClampCoord(c + int2(-1, 0)), 0)).xy;
    const float2 vR = u_SrcVel.Load(int3(ClampCoord(c + int2( 1, 0)), 0)).xy;
    const float2 vB = u_SrcVel.Load(int3(ClampCoord(c + int2( 0,-1)), 0)).xy;
    const float2 vT = u_SrcVel.Load(int3(ClampCoord(c + int2( 0, 1)), 0)).xy;
    const float curl = 0.5f * ((vR.y - vL.y) - (vT.x - vB.x));
    u_DstScalar[c] = curl;

    const float cL = abs(u_SrcScalarA.Load(int3(ClampCoord(c + int2(-1, 0)), 0)));
    const float cR = abs(u_SrcScalarA.Load(int3(ClampCoord(c + int2( 1, 0)), 0)));
    const float cB = abs(u_SrcScalarA.Load(int3(ClampCoord(c + int2( 0,-1)), 0)));
    const float cT = abs(u_SrcScalarA.Load(int3(ClampCoord(c + int2( 0, 1)), 0)));
    float2 eta = float2(cR - cL, cT - cB);
    const float len = length(eta);
    float2 force = float2(0.0f, 0.0f);
    if (len > 1e-5f) {
        eta /= len;
        force = float2(eta.y, -eta.x) * (curl * u_SimParams.z);
    }
    const float2 vel = u_SrcVel.Load(int3(c, 0)).xy + force * u_SimParams.x;
    u_DstVel[c] = float4(vel, 0.0f, 0.0f);
}

[numthreads(8, 8, 1)]
void CSFluidDivergence(uint3 dtid : SV_DispatchThreadID) {
    const int2 res = int2((int)u_GridAndDt.x, (int)u_GridAndDt.y);
    if ((int)dtid.x >= res.x || (int)dtid.y >= res.y) return;

    const int2 c = int2(dtid.xy);
    const float2 vL = u_SrcVel.Load(int3(ClampCoord(c + int2(-1, 0)), 0)).xy;
    const float2 vR = u_SrcVel.Load(int3(ClampCoord(c + int2( 1, 0)), 0)).xy;
    const float2 vB = u_SrcVel.Load(int3(ClampCoord(c + int2( 0,-1)), 0)).xy;
    const float2 vT = u_SrcVel.Load(int3(ClampCoord(c + int2( 0, 1)), 0)).xy;
    const float div = 0.5f * ((vR.x - vL.x) + (vT.y - vB.y));
    u_DstScalar[c] = div;
}

[numthreads(8, 8, 1)]
void CSFluidJacobiPressure(uint3 dtid : SV_DispatchThreadID) {
    const int2 res = int2((int)u_GridAndDt.x, (int)u_GridAndDt.y);
    if ((int)dtid.x >= res.x || (int)dtid.y >= res.y) return;

    const int2 c = int2(dtid.xy);
    const float pL = u_SrcScalarA.Load(int3(ClampCoord(c + int2(-1, 0)), 0));
    const float pR = u_SrcScalarA.Load(int3(ClampCoord(c + int2( 1, 0)), 0));
    const float pB = u_SrcScalarA.Load(int3(ClampCoord(c + int2( 0,-1)), 0));
    const float pT = u_SrcScalarA.Load(int3(ClampCoord(c + int2( 0, 1)), 0));
    const float div = u_SrcScalarB.Load(int3(c, 0));
    u_DstScalar[c] = 0.25f * (pL + pR + pB + pT - div);
}

[numthreads(8, 8, 1)]
void CSFluidSubtractGradient(uint3 dtid : SV_DispatchThreadID) {
    const int2 res = int2((int)u_GridAndDt.x, (int)u_GridAndDt.y);
    if ((int)dtid.x >= res.x || (int)dtid.y >= res.y) return;

    const int2 c = int2(dtid.xy);
    const float pL = u_SrcScalarA.Load(int3(ClampCoord(c + int2(-1, 0)), 0));
    const float pR = u_SrcScalarA.Load(int3(ClampCoord(c + int2( 1, 0)), 0));
    const float pB = u_SrcScalarA.Load(int3(ClampCoord(c + int2( 0,-1)), 0));
    const float pT = u_SrcScalarA.Load(int3(ClampCoord(c + int2( 0, 1)), 0));
    float2 vel = u_SrcVel.Load(int3(c, 0)).xy;
    vel -= 0.5f * float2(pR - pL, pT - pB);
    // Clamp velocity to avoid numerical blow-up on extreme splats
    const float maxSpd = 64.0f;
    const float spd = length(vel);
    if (spd > maxSpd) vel *= (maxSpd / spd);
    u_DstVel[c] = float4(vel, 0.0f, 0.0f);
}

[numthreads(8, 8, 1)]
void CSFluidAdvect(uint3 dtid : SV_DispatchThreadID) {
    const int2 res = int2((int)u_GridAndDt.x, (int)u_GridAndDt.y);
    if ((int)dtid.x >= res.x || (int)dtid.y >= res.y) return;

    const int2 c = int2(dtid.xy);
    const float2 uv = (float2(c) + 0.5f) * u_GridAndDt.zw;
    const float2 vel = u_SrcVel.Load(int3(c, 0)).xy;
    const float2 prevUV = clamp(uv - vel * (u_SimParams.x * u_GridAndDt.zw), float2(0.0f, 0.0f), float2(1.0f, 1.0f));
    const float2 advVel = u_SrcVel.SampleLevel(u_LinearClamp, prevUV, 0.0f).xy * u_SimParams.w;
    const float4 advDens = u_SrcDensity.SampleLevel(u_LinearClamp, prevUV, 0.0f) * u_SimParams.y;
    u_DstVel[c] = float4(advVel, 0.0f, 0.0f);
    u_DstDensity[c] = advDens;
}
