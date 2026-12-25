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
#include <cstdint>

namespace Kite {

    enum class PoseSearchSIMDMode : uint8_t {
        Scalar = 0,
        SSE2 = 1,
        AVX2 = 2
    };

    KITE_API PoseSearchSIMDMode GetActivePoseSearchSIMDMode() noexcept;
    /// modeOverride: -1 = auto CPUID detect, 0 = Scalar, 1 = SSE2, 2 = AVX2 (if host supports AVX2+FMA).
    KITE_API void SetForcedPoseSearchSIMDMode(int modeOverride) noexcept;

    KITE_API float ComputeMaskedL2SqSIMD(const float* a,
                                         const float* b,
                                         const float* maskFloat,
                                         uint32_t dim) noexcept;

    KITE_API float ComputeL2SqSIMD(const float* a,
                                   const float* b,
                                   uint32_t dim) noexcept;

    KITE_API void ComputeL2SqBatchSIMD(const float* matrixRows,
                                       uint32_t rowCount,
                                       uint32_t dim,
                                       const float* query,
                                       float* outDists) noexcept;

    namespace Detail::AVX2 {
        float ComputeMaskedL2Sq_AVX2(const float* a,
                                     const float* b,
                                     const float* maskFloat,
                                     uint32_t dim) noexcept;

        float ComputeL2Sq_AVX2(const float* a,
                               const float* b,
                               uint32_t dim) noexcept;

        void ComputeL2SqBatch_AVX2(const float* matrixRows,
                                   uint32_t rowCount,
                                   uint32_t dim,
                                   const float* query,
                                   float* outDists) noexcept;
    } // namespace Detail::AVX2

} // namespace Kite
