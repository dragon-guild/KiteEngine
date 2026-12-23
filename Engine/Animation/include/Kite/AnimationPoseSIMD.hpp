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

#include <Kite/Export.hpp>
#include <Kite/AnimationPose.hpp>
#include <glm/glm.hpp>
#include <cstdint>
#include <span>

namespace Kite {

    enum class PoseSIMDPath : uint8_t {
        Scalar = 0,
        SSE2 = 1,
        AVX2 = 2
    };

    /// 32-byte aligned Structure-of-Arrays (SoA) local pose buffer padded to 8-bone lanes
    /// for branchless 4-wide SSE2 / 8-wide AVX2 pose blending and TRS-to-matrix evaluation.
    class AnimationPoseSoA {
    public:
        static constexpr size_t AlignmentBytes = 32u;
        static constexpr size_t LanePadding = 8u;

        AnimationPoseSoA() = default;
        KITE_API ~AnimationPoseSoA();

        KITE_API AnimationPoseSoA(const AnimationPoseSoA& other);
        KITE_API AnimationPoseSoA& operator=(const AnimationPoseSoA& other);
        KITE_API AnimationPoseSoA(AnimationPoseSoA&& other) noexcept;
        KITE_API AnimationPoseSoA& operator=(AnimationPoseSoA&& other) noexcept;

        KITE_API void Resize(size_t boneCount);
        KITE_API void Clear() noexcept;

        KITE_API void PackFromAoS(std::span<const BoneTransform> src);
        KITE_API void UnpackToAoS(std::span<BoneTransform> dst) const;

        size_t GetBoneCount() const noexcept { return m_BoneCount; }
        size_t GetPaddedCount() const noexcept { return m_PaddedCount; }
        bool IsEmpty() const noexcept { return m_BoneCount == 0u; }

        float* PosX = nullptr;
        float* PosY = nullptr;
        float* PosZ = nullptr;
        float* RotX = nullptr;
        float* RotY = nullptr;
        float* RotZ = nullptr;
        float* RotW = nullptr;
        float* ScaleX = nullptr;
        float* ScaleY = nullptr;
        float* ScaleZ = nullptr;

    private:
        void ReleaseStorage() noexcept;
        void RebindChannelPointers() noexcept;

        float* m_Storage = nullptr;
        size_t m_BoneCount = 0u;
        size_t m_PaddedCount = 0u;
        size_t m_CapacityPadded = 0u;
    };

    KITE_API bool IsAVX2SupportedByHost() noexcept;
    KITE_API PoseSIMDPath GetActivePoseSIMDPath() noexcept;
    /// Test-only override: -1 = runtime CPUID auto, 0 = Scalar, 1 = SSE2, 2 = AVX2 (clamped to host capability).
    KITE_API void SetForcedPoseSIMDPathForTests(int mode) noexcept;
    KITE_API int GetForcedPoseSIMDPathForTests() noexcept;

    KITE_API void BlendPosesSoA(const AnimationPoseSoA& a,
                                const AnimationPoseSoA& b,
                                float weight,
                                AnimationPoseSoA& out) noexcept;

    KITE_API void BlendPosesAoS(const BoneTransform* a,
                                const BoneTransform* b,
                                size_t count,
                                float weight,
                                BoneTransform* out) noexcept;

    KITE_API void ComputeLinearGlobalMatricesSIMD(const BoneTransform* localTransforms,
                                                  const int32_t* parentIndices,
                                                  size_t totalBones,
                                                  size_t activeBones,
                                                  const glm::mat4* bindLocalMatrices,
                                                  glm::mat4* outGlobals) noexcept;

    KITE_API void ComputeGlobalMatricesWithOrderSIMD(const BoneTransform* localTransforms,
                                                     const int32_t* parentIndices,
                                                     const size_t* evalOrder,
                                                     size_t count,
                                                     glm::mat4* outGlobals) noexcept;

    KITE_API void ComputeSkinningMatricesSIMD(const glm::mat4* globals,
                                              const glm::mat4* invBindMatrices,
                                              size_t count,
                                              glm::mat4* outSkinning) noexcept;

    KITE_API void ComputePackedSkinningMatricesSIMD(const glm::mat4* globals,
                                                    const glm::mat4* invBindMatrices,
                                                    size_t count,
                                                    PackedBoneMatrix3x4* outPacked) noexcept;

    KITE_API void ComputeLinearFKAndSkinningPackedSIMD(const BoneTransform* localTransforms,
                                                       const int32_t* parentIndices,
                                                       const glm::mat4* invBindMatrices,
                                                       size_t totalBones,
                                                       size_t activeBones,
                                                       const glm::mat4* bindLocalMatrices,
                                                       glm::mat4* outGlobals,
                                                       PackedBoneMatrix3x4* outPackedSkinning) noexcept;

    KITE_API void ComputeLinearFKSoAAndSkinningPackedSIMD(const AnimationPoseSoA& poseSoA,
                                                          const int32_t* parentIndices,
                                                          const glm::mat4* invBindMatrices,
                                                          size_t totalBones,
                                                          size_t activeBones,
                                                          const glm::mat4* bindLocalMatrices,
                                                          glm::mat4* outGlobals,
                                                          PackedBoneMatrix3x4* outPackedSkinning) noexcept;

} // namespace Kite
