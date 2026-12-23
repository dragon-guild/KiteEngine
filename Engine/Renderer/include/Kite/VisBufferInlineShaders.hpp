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

#pragma once

namespace Kite {
    inline constexpr const char* kVisWaveClearShaderSource = R"KITE_WC(
RWStructuredBuffer<uint> out_WaveTelemetry : register(u10, space2);
[numthreads(4, 1, 1)]
void CSMain(uint3 dtid : SV_DispatchThreadID) {
    if (dtid.x < 4u) {
        out_WaveTelemetry[dtid.x] = 0u;
    }
}
)KITE_WC";

    inline constexpr const char* kVisCompositeShaderHLSL = R"(
            Texture2D<float4> g_VisResolveTex : register(t0, space1);
            SamplerState      g_VisCompositeSampler : register(s0, space1);

            struct VSOut {
                float4 Position : SV_Position;
                float2 TexCoord : TEXCOORD0;
            };

            VSOut VSMain(uint vid : SV_VertexID) {
                float2 pos = float2((vid << 1) & 2, vid & 2);
                VSOut o;
                o.TexCoord = pos;
                o.Position = float4(pos.x * 2.0 - 1.0, 1.0 - pos.y * 2.0, 0.0, 1.0);
                return o;
            }

            float4 PSMain(VSOut i) : SV_Target0 {
                return g_VisResolveTex.SampleLevel(g_VisCompositeSampler, i.TexCoord, 0.0);
            }
        )";
}
