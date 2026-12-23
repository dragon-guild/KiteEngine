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

RWTexture2D<uint> out_ClearCorrHash : register(u0, space2);
cbuffer ClearCorrConstants : register(b0, space0) {
    uint4 u_ClearSize;
};
[numthreads(16, 16, 1)]
void CSClearCorrespondence(uint3 dtid : SV_DispatchThreadID) {
    if (dtid.x < u_ClearSize.x && dtid.y < u_ClearSize.y) {
        out_ClearCorrHash[int2(dtid.xy)] = 0u;
    }
}
