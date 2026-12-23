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

cbuffer ClearCB : register(b0, space0) {
    uint4 u_GridDims;
};
#if defined(__spirv__)
[[vk::image_format("r32ui")]]
#endif
RWTexture3D<uint>        u_FroxelVolumeCount : register(u0, space2);
RWStructuredBuffer<uint> g_LocalFogTelemetry : register(u1, space2);

[numthreads(4, 4, 4)]
void CSClear(uint3 dtid : SV_DispatchThreadID) {
    if (dtid.x == 0u && dtid.y == 0u && dtid.z == 0u) {
        g_LocalFogTelemetry[0] = 0u;
        g_LocalFogTelemetry[1] = 0u;
        g_LocalFogTelemetry[2] = 0u;
        g_LocalFogTelemetry[3] = 0u;
    }
    if (dtid.x < u_GridDims.x && dtid.y < u_GridDims.y && dtid.z < u_GridDims.z) {
        u_FroxelVolumeCount[dtid] = 0u;
    }
}
