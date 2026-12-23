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

#include <Kite/AnimationPoseSIMD.hpp>

namespace Kite::Detail::AVX2 {

    void BlendPosesSoA_AVX2(const float* aPosX, const float* aPosY, const float* aPosZ,
                            const float* aRotX, const float* aRotY, const float* aRotZ, const float* aRotW,
                            const float* aScaleX, const float* aScaleY, const float* aScaleZ,
                            const float* bPosX, const float* bPosY, const float* bPosZ,
                            const float* bRotX, const float* bRotY, const float* bRotZ, const float* bRotW,
                            const float* bScaleX, const float* bScaleY, const float* bScaleZ,
                            float* oPosX, float* oPosY, float* oPosZ,
                            float* oRotX, float* oRotY, float* oRotZ, float* oRotW,
                            float* oScaleX, float* oScaleY, float* oScaleZ,
                            size_t paddedCount,
                            float factor) noexcept;

    void BlendPosesAoS_AVX2(const BoneTransform* a,
                            const BoneTransform* b,
                            size_t count,
                            float factor,
                            BoneTransform* out) noexcept;

    void ComputeLinearGlobalMatrices_AVX2(const BoneTransform* localTransforms,
                                         const int32_t* parentIndices,
                                         size_t totalBones,
                                         size_t activeBones,
                                         const glm::mat4* bindLocalMatrices,
                                         glm::mat4* outGlobals) noexcept;

    void ComputeLinearFKAndSkinningPacked_AVX2(const BoneTransform* localTransforms,
                                              const int32_t* parentIndices,
                                              const glm::mat4* invBindMatrices,
                                              size_t totalBones,
                                              size_t activeBones,
                                              const glm::mat4* bindLocalMatrices,
                                              glm::mat4* outGlobals,
                                              PackedBoneMatrix3x4* outPackedSkinning) noexcept;

    void ComputeLinearFKSoAAndSkinningPacked_AVX2(const AnimationPoseSoA& poseSoA,
                                                 const int32_t* parentIndices,
                                                 const glm::mat4* invBindMatrices,
                                                 size_t totalBones,
                                                 size_t activeBones,
                                                 const glm::mat4* bindLocalMatrices,
                                                 glm::mat4* outGlobals,
                                                 PackedBoneMatrix3x4* outPackedSkinning) noexcept;

    void ComputePackedSkinningMatrices_AVX2(const glm::mat4* globals,
                                           const glm::mat4* invBindMatrices,
                                           size_t count,
                                           PackedBoneMatrix3x4* outPacked) noexcept;

    void ComputeSkinningMatrices_AVX2(const glm::mat4* globals,
                                     const glm::mat4* invBindMatrices,
                                     size_t count,
                                     glm::mat4* outSkinning) noexcept;

} // namespace Kite::Detail::AVX2
