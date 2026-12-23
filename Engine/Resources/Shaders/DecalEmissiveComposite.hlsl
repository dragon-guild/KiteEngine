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
// DecalEmissiveComposite.hlsl - Additive HDR Emissive Decal Composite Pass
// Dual-compiled HLSL 2021 (DXIL 6.0 & SPIR-V 1.3).
// Composites out_DecalDBufferEmissive onto ForwardOutSlot after opaque lighting.
// =============================================================================

Texture2D<float4> u_DecalDBufferEmissive : register(t0, space0);

struct VSOut {
    float4 Position : SV_Position;
};

VSOut VSMain(uint vid : SV_VertexID) {
    VSOut o;
    float2 uv = float2((vid << 1) & 2, vid & 2);
    o.Position = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
    return o;
}

float4 PSMain(VSOut input) : SV_Target0 {
    uint width = 1u;
    uint height = 1u;
    u_DecalDBufferEmissive.GetDimensions(width, height);
    int2 maxCoord = max(int2(int(width) - 1, int(height) - 1), int2(0, 0));
    int2 coord = clamp(int2(input.Position.xy), int2(0, 0), maxCoord);
    float3 emissive = max(u_DecalDBufferEmissive.Load(int3(coord, 0)).rgb, 0.0);
    return float4(emissive, 0.0);
}
