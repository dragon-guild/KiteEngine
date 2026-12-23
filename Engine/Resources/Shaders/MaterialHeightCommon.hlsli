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

#ifndef KITE_MATERIAL_HEIGHT_COMMON
#define KITE_MATERIAL_HEIGHT_COMMON

// Linear UNORM8. Codes 0..250 carry height, 251..254 are reserved, 255 is RGB-only.
#define KITE_ORM_ALPHA_HEIGHT_SENTINEL (250.5 / 255.0)

float KiteDecodeORMAlphaHeightOr(float a, float center) {
    return a < KITE_ORM_ALPHA_HEIGHT_SENTINEL ? saturate(a * (255.0 / 250.0)) : center;
}

float KiteDecodeORMAlphaHeight(float a) {
    return KiteDecodeORMAlphaHeightOr(a, 0.5);
}
#endif
