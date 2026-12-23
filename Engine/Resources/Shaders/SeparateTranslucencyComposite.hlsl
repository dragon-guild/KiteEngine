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
// SeparateTranslucencyComposite.hlsl - After-DOF Separate Translucency Over-Composite
// Composites pre-accumulated SeparateTranslucency (.rgb = premul HDR, .a = transmittance)
// over the DOF-blurred color buffer via hardware blend ONE / SRC_ALPHA.
// =============================================================================

Texture2D    u_SeparateTranslucency : register(t0, space1);
SamplerState u_LinearSampler        : register(s0, space1);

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

float4 PSMain(VSOutput input) : SV_Target {
    float4 sep = u_SeparateTranslucency.SampleLevel(u_LinearSampler, input.TexCoord, 0);
    float3 rgb = (any(isnan(sep.rgb)) || any(isinf(sep.rgb)))
        ? float3(0.0, 0.0, 0.0)
        : clamp(sep.rgb, float3(0.0, 0.0, 0.0), float3(65000.0, 65000.0, 65000.0));
    float transmittance = (isnan(sep.a) || isinf(sep.a)) ? 1.0 : saturate(sep.a);
    return float4(rgb, transmittance);
}
