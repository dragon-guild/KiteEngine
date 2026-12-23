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

#ifndef KITE_MPC_BINDLESS_HELPERS_DEFINED
#define KITE_MPC_BINDLESS_HELPERS_DEFINED

// MaterialParameterCollection bindless header at [0..2560) of g_MaterialGraphParamHeap (t1, space9).
// Requires `ByteAddressBuffer g_MaterialGraphParamHeap : register(t1, space9);` declared prior to include.
// Slot stride = 640 B: 32 scalars (128 B) + 32 float4 vectors (512 B).
float KiteLoadMaterialCollectionScalarBindless(uint slotIdx, uint paramIdx) {
    uint s = min(slotIdx, 3u);
    uint p = min(paramIdx, 31u);
    uint byteAddr = s * 640u + p * 4u;
    return asfloat(g_MaterialGraphParamHeap.Load(byteAddr));
}

float4 KiteLoadMaterialCollectionVectorBindless(uint slotIdx, uint paramIdx) {
    uint s = min(slotIdx, 3u);
    uint p = min(paramIdx, 31u);
    uint byteAddr = s * 640u + 128u + p * 16u;
    return asfloat(g_MaterialGraphParamHeap.Load4(byteAddr));
}

#endif
