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

#include <Kite/PoseSearchSIMD.hpp>

#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
#include <immintrin.h>

namespace Kite::Detail::AVX2 {
namespace {

    inline float HorizontalSum_AVX2(__m256 v) noexcept {
        const __m128 lo = _mm256_castps256_ps128(v);
        const __m128 hi = _mm256_extractf128_ps(v, 1);
        __m128 s = _mm_add_ps(lo, hi);
        const __m128 shuf = _mm_movehdup_ps(s);
        s = _mm_add_ps(s, shuf);
        const __m128 shuf2 = _mm_movehl_ps(shuf, s);
        s = _mm_add_ss(s, shuf2);
        return _mm_cvtss_f32(s);
    }

} // namespace

    float ComputeMaskedL2Sq_AVX2(const float* a,
                                 const float* b,
                                 const float* maskFloat,
                                 uint32_t dim) noexcept {
        __m256 acc = _mm256_setzero_ps();
        uint32_t i = 0u;
        for (; i + 8u <= dim; i += 8u) {
            const __m256 va = _mm256_loadu_ps(a + i);
            const __m256 vb = _mm256_loadu_ps(b + i);
            const __m256 vm = _mm256_loadu_ps(maskFloat + i);
            const __m256 diff = _mm256_sub_ps(va, vb);
            const __m256 sq = _mm256_mul_ps(diff, diff);
            acc = _mm256_fmadd_ps(sq, vm, acc);
        }
        float sum = HorizontalSum_AVX2(acc);
        for (; i < dim; ++i) {
            const float d = a[i] - b[i];
            sum += d * d * maskFloat[i];
        }
        return sum;
    }

    float ComputeL2Sq_AVX2(const float* a,
                           const float* b,
                           uint32_t dim) noexcept {
        __m256 acc = _mm256_setzero_ps();
        uint32_t i = 0u;
        for (; i + 8u <= dim; i += 8u) {
            const __m256 va = _mm256_loadu_ps(a + i);
            const __m256 vb = _mm256_loadu_ps(b + i);
            const __m256 diff = _mm256_sub_ps(va, vb);
            acc = _mm256_fmadd_ps(diff, diff, acc);
        }
        float sum = HorizontalSum_AVX2(acc);
        for (; i < dim; ++i) {
            const float d = a[i] - b[i];
            sum += d * d;
        }
        return sum;
    }

    void ComputeL2SqBatch_AVX2(const float* matrixRows,
                               uint32_t rowCount,
                               uint32_t dim,
                               const float* query,
                               float* outDists) noexcept {
        for (uint32_t r = 0u; r < rowCount; ++r) {
            const float* row = matrixRows + static_cast<size_t>(r) * dim;
            __m256 acc = _mm256_setzero_ps();
            uint32_t i = 0u;
            for (; i + 8u <= dim; i += 8u) {
                const __m256 va = _mm256_loadu_ps(row + i);
                const __m256 vb = _mm256_loadu_ps(query + i);
                const __m256 diff = _mm256_sub_ps(va, vb);
                acc = _mm256_fmadd_ps(diff, diff, acc);
            }
            float sum = HorizontalSum_AVX2(acc);
            for (; i < dim; ++i) {
                const float d = row[i] - query[i];
                sum += d * d;
            }
            outDists[r] = sum;
        }
    }

} // namespace Kite::Detail::AVX2

#else

namespace Kite::Detail::AVX2 {

    float ComputeMaskedL2Sq_AVX2(const float* a, const float* b, const float* maskFloat, uint32_t dim) noexcept {
        float sum = 0.0f;
        for (uint32_t i = 0u; i < dim; ++i) {
            const float d = a[i] - b[i];
            sum += d * d * maskFloat[i];
        }
        return sum;
    }

    float ComputeL2Sq_AVX2(const float* a, const float* b, uint32_t dim) noexcept {
        float sum = 0.0f;
        for (uint32_t i = 0u; i < dim; ++i) {
            const float d = a[i] - b[i];
            sum += d * d;
        }
        return sum;
    }

    void ComputeL2SqBatch_AVX2(const float* matrixRows,
                               uint32_t rowCount,
                               uint32_t dim,
                               const float* query,
                               float* outDists) noexcept {
        for (uint32_t r = 0u; r < rowCount; ++r) {
            outDists[r] = ComputeL2Sq_AVX2(matrixRows + static_cast<size_t>(r) * dim, query, dim);
        }
    }

} // namespace Kite::Detail::AVX2

#endif
