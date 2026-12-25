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

#include <atomic>
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
#include <emmintrin.h>
#define KITE_PS_HAS_SSE2 1
#else
#define KITE_PS_HAS_SSE2 0
#endif

#ifdef _MSC_VER
#include <intrin.h>
#elif defined(__x86_64__) || defined(_M_X64) || defined(__i386__)
#include <cpuid.h>
#endif

namespace Kite {
namespace {

    std::atomic<int> g_ForcedPoseSearchSIMDMode{ -1 };

    bool DetectHostAVX2FMASupport() noexcept {
#if defined(__x86_64__) || defined(_M_X64) || defined(_M_AMD64) || defined(__i386__)
        int info0[4]{};
        int info1[4]{};
        int info7[4]{};
#ifdef _MSC_VER
        __cpuid(info0, 0);
        if (info0[0] < 7) return false;
        __cpuid(info1, 1);
        const bool hasOSXSAVE = (info1[2] & (1 << 27)) != 0;
        const bool hasAVX = (info1[2] & (1 << 28)) != 0;
        const bool hasFMA = (info1[2] & (1 << 12)) != 0;
        if (!hasOSXSAVE || !hasAVX || !hasFMA) return false;
        const uint64_t xcr0 = _xgetbv(0);
        if ((xcr0 & 0x6ull) != 0x6ull) return false;
        __cpuidex(info7, 7, 0);
        return (info7[1] & (1 << 5)) != 0;
#else
        unsigned int eax = 0, ebx = 0, ecx = 0, edx = 0;
        if (!__get_cpuid(0, &eax, &ebx, &ecx, &edx) || eax < 7) return false;
        __get_cpuid(1, &eax, &ebx, &ecx, &edx);
        const bool hasOSXSAVE = (ecx & (1u << 27)) != 0u;
        const bool hasAVX = (ecx & (1u << 28)) != 0u;
        const bool hasFMA = (ecx & (1u << 12)) != 0u;
        if (!hasOSXSAVE || !hasAVX || !hasFMA) return false;
        uint32_t xcrLo = 0, xcrHi = 0;
        __asm__ volatile("xgetbv" : "=a"(xcrLo), "=d"(xcrHi) : "c"(0));
        if ((xcrLo & 0x6u) != 0x6u) return false;
        __get_cpuid_count(7, 0, &eax, &ebx, &ecx, &edx);
        return (ebx & (1u << 5)) != 0u;
#endif
#else
        return false;
#endif
    }

    bool HostSupportsAVX2() noexcept {
        static const bool s_HasAVX2 = DetectHostAVX2FMASupport();
        return s_HasAVX2;
    }

    float ComputeMaskedL2Sq_Scalar(const float* a, const float* b, const float* maskFloat, uint32_t dim) noexcept {
        float sum = 0.0f;
        for (uint32_t i = 0u; i < dim; ++i) {
            const float d = a[i] - b[i];
            sum += d * d * maskFloat[i];
        }
        return sum;
    }

    float ComputeL2Sq_Scalar(const float* a, const float* b, uint32_t dim) noexcept {
        float sum = 0.0f;
        for (uint32_t i = 0u; i < dim; ++i) {
            const float d = a[i] - b[i];
            sum += d * d;
        }
        return sum;
    }

#if KITE_PS_HAS_SSE2
    inline float HorizontalSum_SSE2(__m128 v) noexcept {
        const __m128 shuf = _mm_shuffle_ps(v, v, _MM_SHUFFLE(2, 3, 0, 1));
        const __m128 sums = _mm_add_ps(v, shuf);
        const __m128 shuf2 = _mm_movehl_ps(shuf, sums);
        const __m128 total = _mm_add_ss(sums, shuf2);
        return _mm_cvtss_f32(total);
    }

    float ComputeMaskedL2Sq_SSE2(const float* a, const float* b, const float* maskFloat, uint32_t dim) noexcept {
        __m128 acc = _mm_setzero_ps();
        uint32_t i = 0u;
        for (; i + 4u <= dim; i += 4u) {
            const __m128 va = _mm_loadu_ps(a + i);
            const __m128 vb = _mm_loadu_ps(b + i);
            const __m128 vm = _mm_loadu_ps(maskFloat + i);
            const __m128 diff = _mm_sub_ps(va, vb);
            const __m128 sq = _mm_mul_ps(diff, diff);
            acc = _mm_add_ps(acc, _mm_mul_ps(sq, vm));
        }
        float sum = HorizontalSum_SSE2(acc);
        for (; i < dim; ++i) {
            const float d = a[i] - b[i];
            sum += d * d * maskFloat[i];
        }
        return sum;
    }

    float ComputeL2Sq_SSE2(const float* a, const float* b, uint32_t dim) noexcept {
        __m128 acc = _mm_setzero_ps();
        uint32_t i = 0u;
        for (; i + 4u <= dim; i += 4u) {
            const __m128 va = _mm_loadu_ps(a + i);
            const __m128 vb = _mm_loadu_ps(b + i);
            const __m128 diff = _mm_sub_ps(va, vb);
            acc = _mm_add_ps(acc, _mm_mul_ps(diff, diff));
        }
        float sum = HorizontalSum_SSE2(acc);
        for (; i < dim; ++i) {
            const float d = a[i] - b[i];
            sum += d * d;
        }
        return sum;
    }
#endif

} // namespace

    PoseSearchSIMDMode GetActivePoseSearchSIMDMode() noexcept {
        const int forced = g_ForcedPoseSearchSIMDMode.load(std::memory_order_relaxed);
        if (forced == 0) return PoseSearchSIMDMode::Scalar;
#if KITE_PS_HAS_SSE2
        if (forced == 1) return PoseSearchSIMDMode::SSE2;
#endif
        if (forced == 2 && HostSupportsAVX2()) return PoseSearchSIMDMode::AVX2;
        if (HostSupportsAVX2()) return PoseSearchSIMDMode::AVX2;
#if KITE_PS_HAS_SSE2
        return PoseSearchSIMDMode::SSE2;
#else
        return PoseSearchSIMDMode::Scalar;
#endif
    }

    void SetForcedPoseSearchSIMDMode(int modeOverride) noexcept {
        g_ForcedPoseSearchSIMDMode.store(modeOverride, std::memory_order_relaxed);
    }

    float ComputeMaskedL2SqSIMD(const float* a,
                                const float* b,
                                const float* maskFloat,
                                uint32_t dim) noexcept {
        const PoseSearchSIMDMode mode = GetActivePoseSearchSIMDMode();
        if (mode == PoseSearchSIMDMode::AVX2) {
            return Detail::AVX2::ComputeMaskedL2Sq_AVX2(a, b, maskFloat, dim);
        }
#if KITE_PS_HAS_SSE2
        if (mode == PoseSearchSIMDMode::SSE2) {
            return ComputeMaskedL2Sq_SSE2(a, b, maskFloat, dim);
        }
#endif
        return ComputeMaskedL2Sq_Scalar(a, b, maskFloat, dim);
    }

    float ComputeL2SqSIMD(const float* a,
                          const float* b,
                          uint32_t dim) noexcept {
        const PoseSearchSIMDMode mode = GetActivePoseSearchSIMDMode();
        if (mode == PoseSearchSIMDMode::AVX2) {
            return Detail::AVX2::ComputeL2Sq_AVX2(a, b, dim);
        }
#if KITE_PS_HAS_SSE2
        if (mode == PoseSearchSIMDMode::SSE2) {
            return ComputeL2Sq_SSE2(a, b, dim);
        }
#endif
        return ComputeL2Sq_Scalar(a, b, dim);
    }

    void ComputeL2SqBatchSIMD(const float* matrixRows,
                              uint32_t rowCount,
                              uint32_t dim,
                              const float* query,
                              float* outDists) noexcept {
        if (!matrixRows || !query || !outDists || rowCount == 0u) return;
        const PoseSearchSIMDMode mode = GetActivePoseSearchSIMDMode();
        if (mode == PoseSearchSIMDMode::AVX2) {
            Detail::AVX2::ComputeL2SqBatch_AVX2(matrixRows, rowCount, dim, query, outDists);
            return;
        }
#if KITE_PS_HAS_SSE2
        if (mode == PoseSearchSIMDMode::SSE2) {
            for (uint32_t r = 0u; r < rowCount; ++r) {
                outDists[r] = ComputeL2Sq_SSE2(matrixRows + static_cast<size_t>(r) * dim, query, dim);
            }
            return;
        }
#endif
        for (uint32_t r = 0u; r < rowCount; ++r) {
            outDists[r] = ComputeL2Sq_Scalar(matrixRows + static_cast<size_t>(r) * dim, query, dim);
        }
    }

} // namespace Kite
