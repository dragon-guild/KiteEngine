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

#include <Kite/PoseSearchPCAPQ.hpp>
#include <Kite/PoseSearchSIMD.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <numeric>

namespace Kite {
namespace {

    constexpr float kPCAContinuingTol = 0.08f;

    uint32_t XorShift32(uint32_t& state) noexcept {
        uint32_t x = state ? state : 0x6D2B79F5u;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        state = x;
        return x;
    }

    float Rand01(uint32_t& state) noexcept {
        return static_cast<float>(XorShift32(state) & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
    }

    bool IsContinuingEntry(const PoseSearchEntry& entry, uint32_t curClip, float curTime, bool curMirrored) noexcept {
        if (entry.ClipIndex != curClip) return false;
        const bool entryMirrored = (entry.Flags & kPoseEntryFlagMirrored) != 0u;
        if (entryMirrored != curMirrored) return false;
        if (entry.ClipDuration > 1e-4f && (entry.Flags & kPoseEntryFlagLooping) != 0u) {
            float t = std::fmod(curTime, entry.ClipDuration);
            if (t < 0.0f) t += entry.ClipDuration;
            float dt = std::abs(entry.SampleTime - t);
            dt = std::min(dt, entry.ClipDuration - dt);
            return dt <= kPCAContinuingTol;
        }
        return std::abs(entry.SampleTime - curTime) <= kPCAContinuingTol;
    }

    float L2Sq(const float* a, const float* b, uint32_t dim) noexcept {
        return ComputeL2SqSIMD(a, b, dim);
    }

    // Deterministic Jacobi eigendecomposition of symmetric n x n matrix A (column/row-major identical).
    void JacobiEigenSymmetric(std::vector<double>& a,
                              uint32_t n,
                              std::vector<double>& eigVals,
                              std::vector<double>& eigVecs) {
        eigVecs.assign(static_cast<size_t>(n) * n, 0.0);
        for (uint32_t i = 0; i < n; ++i) eigVecs[static_cast<size_t>(i) * n + i] = 1.0;

        const uint32_t maxSweeps = 48u;
        for (uint32_t sweep = 0; sweep < maxSweeps; ++sweep) {
            double maxOff = 0.0;
            uint32_t p = 0u, q = 1u;
            for (uint32_t i = 0; i < n; ++i) {
                for (uint32_t j = i + 1u; j < n; ++j) {
                    const double v = std::abs(a[static_cast<size_t>(i) * n + j]);
                    if (v > maxOff) {
                        maxOff = v;
                        p = i;
                        q = j;
                    }
                }
            }
            if (maxOff <= 1e-10) break;

            const double app = a[static_cast<size_t>(p) * n + p];
            const double aqq = a[static_cast<size_t>(q) * n + q];
            const double apq = a[static_cast<size_t>(p) * n + q];
            const double tau = (aqq - app) / (2.0 * apq);
            const double t = (tau >= 0.0)
                ? (1.0 / (tau + std::sqrt(1.0 + tau * tau)))
                : (-1.0 / (-tau + std::sqrt(1.0 + tau * tau)));
            const double c = 1.0 / std::sqrt(1.0 + t * t);
            const double s = t * c;

            for (uint32_t k = 0; k < n; ++k) {
                if (k == p || k == q) continue;
                const double akp = a[static_cast<size_t>(k) * n + p];
                const double akq = a[static_cast<size_t>(k) * n + q];
                const double nkp = c * akp - s * akq;
                const double nkq = s * akp + c * akq;
                a[static_cast<size_t>(k) * n + p] = a[static_cast<size_t>(p) * n + k] = nkp;
                a[static_cast<size_t>(k) * n + q] = a[static_cast<size_t>(q) * n + k] = nkq;
            }
            a[static_cast<size_t>(p) * n + p] = c * c * app - 2.0 * s * c * apq + s * s * aqq;
            a[static_cast<size_t>(q) * n + q] = s * s * app + 2.0 * s * c * apq + c * c * aqq;
            a[static_cast<size_t>(p) * n + q] = a[static_cast<size_t>(q) * n + p] = 0.0;

            for (uint32_t k = 0; k < n; ++k) {
                const double vkp = eigVecs[static_cast<size_t>(k) * n + p];
                const double vkq = eigVecs[static_cast<size_t>(k) * n + q];
                eigVecs[static_cast<size_t>(k) * n + p] = c * vkp - s * vkq;
                eigVecs[static_cast<size_t>(k) * n + q] = s * vkp + c * vkq;
            }
        }

        eigVals.resize(n);
        for (uint32_t i = 0; i < n; ++i) {
            eigVals[i] = std::max(0.0, a[static_cast<size_t>(i) * n + i]);
        }
    }

    struct BinW {
        std::vector<uint8_t> B;
        void U32(uint32_t v) { const size_t o = B.size(); B.resize(o + 4u); std::memcpy(B.data() + o, &v, 4u); }
        void F32(float v) { const size_t o = B.size(); B.resize(o + 4u); std::memcpy(B.data() + o, &v, 4u); }
        void Raw(const void* p, size_t n) {
            if (n == 0u) return;
            const size_t o = B.size(); B.resize(o + n); std::memcpy(B.data() + o, p, n);
        }
    };

    struct BinR {
        std::span<const uint8_t> D;
        size_t P = 0u;
        bool Good = true;
        uint32_t U32() {
            if (!Good || P + 4u > D.size()) { Good = false; return 0u; }
            uint32_t v = 0u; std::memcpy(&v, D.data() + P, 4u); P += 4u; return v;
        }
        float F32() {
            if (!Good || P + 4u > D.size()) { Good = false; return 0.0f; }
            float v = 0.0f; std::memcpy(&v, D.data() + P, 4u); P += 4u; return v;
        }
        bool Raw(void* dst, size_t n) {
            if (!Good || P + n > D.size()) { Good = false; return false; }
            if (n > 0u) std::memcpy(dst, D.data() + P, n);
            P += n;
            return true;
        }
    };

} // namespace

    void PoseSearchPCAPQIndex::ProjectToPCA(const float* x, float* outPca) const noexcept {
        for (uint32_t k = 0; k < m_PcaDim; ++k) {
            const float* row = m_Basis.data() + static_cast<size_t>(k) * m_InputDim;
            float dot = 0.0f;
            for (uint32_t d = 0; d < m_InputDim; ++d) {
                dot += (x[d] - m_Mean[d]) * row[d];
            }
            outPca[k] = dot;
        }
        for (uint32_t k = m_PcaDim; k < m_PaddedDim; ++k) {
            outPca[k] = 0.0f;
        }
    }

    void PoseSearchPCAPQIndex::TrainKMeans(const std::vector<float>& data,
                                           uint32_t numPoints,
                                           uint32_t dim,
                                           uint32_t numClusters,
                                           uint32_t maxIters,
                                           uint32_t seed,
                                           std::vector<float>& outCentroids) const {
        const uint32_t k = std::max(1u, std::min(numClusters, numPoints));
        outCentroids.assign(static_cast<size_t>(k) * dim, 0.0f);
        if (numPoints == 0u || dim == 0u) return;

        // Deterministic k-means++ seeding.
        uint32_t rng = seed;
        const uint32_t firstIdx = XorShift32(rng) % numPoints;
        std::memcpy(outCentroids.data(), data.data() + static_cast<size_t>(firstIdx) * dim, dim * sizeof(float));

        std::vector<float> minDistSq(numPoints, std::numeric_limits<float>::max());
        for (uint32_t c = 1u; c < k; ++c) {
            const float* prevC = outCentroids.data() + static_cast<size_t>(c - 1u) * dim;
            double totalWeight = 0.0;
            for (uint32_t i = 0; i < numPoints; ++i) {
                const float d2 = L2Sq(data.data() + static_cast<size_t>(i) * dim, prevC, dim);
                if (d2 < minDistSq[i]) minDistSq[i] = d2;
                totalWeight += static_cast<double>(minDistSq[i]);
            }
            uint32_t chosen = c % numPoints;
            if (totalWeight > 1e-12) {
                const double target = static_cast<double>(Rand01(rng)) * totalWeight;
                double accum = 0.0;
                for (uint32_t i = 0; i < numPoints; ++i) {
                    accum += static_cast<double>(minDistSq[i]);
                    if (accum >= target) { chosen = i; break; }
                }
            } else {
                chosen = (firstIdx + c) % numPoints;
            }
            std::memcpy(outCentroids.data() + static_cast<size_t>(c) * dim,
                        data.data() + static_cast<size_t>(chosen) * dim,
                        dim * sizeof(float));
        }

        // Lloyd refinement.
        std::vector<uint32_t> assign(numPoints, 0u);
        std::vector<double> sums(static_cast<size_t>(k) * dim, 0.0);
        std::vector<uint32_t> counts(k, 0u);

        for (uint32_t iter = 0; iter < std::max(1u, maxIters); ++iter) {
            bool changed = false;
            for (uint32_t i = 0; i < numPoints; ++i) {
                const float* p = data.data() + static_cast<size_t>(i) * dim;
                float bestD = std::numeric_limits<float>::max();
                uint32_t bestC = 0u;
                for (uint32_t c = 0; c < k; ++c) {
                    const float d = L2Sq(p, outCentroids.data() + static_cast<size_t>(c) * dim, dim);
                    if (d < bestD) { bestD = d; bestC = c; }
                }
                if (assign[i] != bestC) { assign[i] = bestC; changed = true; }
            }
            std::fill(sums.begin(), sums.end(), 0.0);
            std::fill(counts.begin(), counts.end(), 0u);
            for (uint32_t i = 0; i < numPoints; ++i) {
                const uint32_t c = assign[i];
                ++counts[c];
                const float* p = data.data() + static_cast<size_t>(i) * dim;
                double* s = sums.data() + static_cast<size_t>(c) * dim;
                for (uint32_t d = 0; d < dim; ++d) s[d] += static_cast<double>(p[d]);
            }
            for (uint32_t c = 0; c < k; ++c) {
                if (counts[c] == 0u) continue;
                const double inv = 1.0 / static_cast<double>(counts[c]);
                float* dst = outCentroids.data() + static_cast<size_t>(c) * dim;
                for (uint32_t d = 0; d < dim; ++d) dst[d] = static_cast<float>(sums[static_cast<size_t>(c) * dim + d] * inv);
            }
            if (!changed) break;
        }
    }

    bool PoseSearchPCAPQIndex::Build(std::span<const float> normalizedFeatures,
                                     uint32_t entryCount,
                                     uint32_t featureDim,
                                     const PoseSearchPCAPQConfig& config,
                                     std::string* outError) {
        if (outError) outError->clear();
        auto fail = [&](const std::string& msg) {
            if (outError) *outError = msg;
            return false;
        };

        if (entryCount == 0u || featureDim == 0u || featureDim > kMaxPaddedDim) {
            return fail("PoseSearchPCAPQIndex::Build invalid entryCount or featureDim");
        }
        if (normalizedFeatures.size() != static_cast<size_t>(entryCount) * featureDim) {
            return fail("PoseSearchPCAPQIndex::Build feature buffer size mismatch");
        }

        m_Config = config;
        m_InputDim = featureDim;
        m_SubspaceCount = std::clamp(config.SubspaceCount, 1u, kMaxSubspaces);
        if (m_SubspaceCount > featureDim) m_SubspaceCount = featureDim;

        // Deterministic stratified sample for PCA & k-means training.
        const uint32_t trainCount = std::min(entryCount, std::max(64u, config.MaxTrainingSamples));
        std::vector<uint32_t> trainIdx(trainCount);
        for (uint32_t i = 0; i < trainCount; ++i) {
            trainIdx[i] = static_cast<uint32_t>((static_cast<uint64_t>(i) * entryCount) / trainCount);
        }

        // 1. Compute mean and covariance on training samples.
        m_Mean.assign(m_InputDim, 0.0f);
        for (uint32_t i = 0; i < trainCount; ++i) {
            const float* row = normalizedFeatures.data() + static_cast<size_t>(trainIdx[i]) * m_InputDim;
            for (uint32_t d = 0; d < m_InputDim; ++d) m_Mean[d] += row[d];
        }
        const float invT = 1.0f / static_cast<float>(trainCount);
        for (uint32_t d = 0; d < m_InputDim; ++d) m_Mean[d] *= invT;

        std::vector<double> cov(static_cast<size_t>(m_InputDim) * m_InputDim, 0.0);
        std::vector<double> centered(m_InputDim, 0.0);
        for (uint32_t i = 0; i < trainCount; ++i) {
            const float* row = normalizedFeatures.data() + static_cast<size_t>(trainIdx[i]) * m_InputDim;
            for (uint32_t d = 0; d < m_InputDim; ++d) centered[d] = static_cast<double>(row[d] - m_Mean[d]);
            for (uint32_t r = 0; r < m_InputDim; ++r) {
                const double cr = centered[r];
                for (uint32_t c = r; c < m_InputDim; ++c) {
                    cov[static_cast<size_t>(r) * m_InputDim + c] += cr * centered[c];
                }
            }
        }
        const double invCov = 1.0 / std::max(1.0, static_cast<double>(trainCount) - 1.0);
        for (uint32_t r = 0; r < m_InputDim; ++r) {
            for (uint32_t c = r; c < m_InputDim; ++c) {
                const double v = cov[static_cast<size_t>(r) * m_InputDim + c] * invCov;
                cov[static_cast<size_t>(r) * m_InputDim + c] = v;
                cov[static_cast<size_t>(c) * m_InputDim + r] = v;
            }
        }

        std::vector<double> eigVals, eigVecs;
        JacobiEigenSymmetric(cov, m_InputDim, eigVals, eigVecs);
        std::vector<uint32_t> order(m_InputDim);
        std::iota(order.begin(), order.end(), 0u);
        std::sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) { return eigVals[a] > eigVals[b]; });

        double totalVar = 0.0;
        for (double v : eigVals) totalVar += v;
        double targetRatio = std::clamp(static_cast<double>(config.TargetVarianceRatio), 0.5, 1.0);
        double cumVar = 0.0;
        uint32_t k = m_InputDim;
        if (totalVar > 1e-12) {
            k = 0u;
            for (uint32_t i = 0; i < m_InputDim; ++i) {
                cumVar += eigVals[order[i]];
                ++k;
                if (cumVar / totalVar >= targetRatio) break;
            }
        }
        m_PcaDim = std::max(1u, k);
        m_SubDim = (m_PcaDim + m_SubspaceCount - 1u) / m_SubspaceCount;
        m_PaddedDim = m_SubDim * m_SubspaceCount;
        if (m_PaddedDim > kMaxPaddedDim) {
            m_PcaDim = std::min(m_PcaDim, kMaxPaddedDim);
            m_SubDim = std::max(1u, m_PcaDim / m_SubspaceCount);
            m_PaddedDim = m_SubDim * m_SubspaceCount;
            m_PcaDim = m_PaddedDim;
        }
        double keptVar = 0.0;
        for (uint32_t i = 0; i < m_PcaDim; ++i) keptVar += eigVals[order[i]];
        const float explained = (totalVar > 1e-12) ? static_cast<float>(keptVar / totalVar) : 1.0f;

        m_Basis.assign(static_cast<size_t>(m_PcaDim) * m_InputDim, 0.0f);
        for (uint32_t i = 0; i < m_PcaDim; ++i) {
            const uint32_t col = order[i];
            for (uint32_t d = 0; d < m_InputDim; ++d) {
                m_Basis[static_cast<size_t>(i) * m_InputDim + d] =
                    static_cast<float>(eigVecs[static_cast<size_t>(d) * m_InputDim + col]);
            }
        }

        // 2. Project training samples & train coarse IVF centroids.
        std::vector<float> trainPca(static_cast<size_t>(trainCount) * m_PaddedDim, 0.0f);
        for (uint32_t i = 0; i < trainCount; ++i) {
            ProjectToPCA(normalizedFeatures.data() + static_cast<size_t>(trainIdx[i]) * m_InputDim,
                         trainPca.data() + static_cast<size_t>(i) * m_PaddedDim);
        }

        const uint32_t maxReasonableClusters = std::max(1u, entryCount / 16u);
        m_CoarseClusters = std::max(1u, std::min({ config.CoarseClusters, maxReasonableClusters, trainCount }));
        TrainKMeans(trainPca, trainCount, m_PaddedDim, m_CoarseClusters, config.MaxKMeansIters, config.Seed, m_CoarseCentroids);

        // 3. Compute training residuals & train 8-bit PQ sub-space codebooks.
        m_PQCentroids = std::max(1u, std::min(kPQCentroids, trainCount));
        std::vector<float> subTrain(static_cast<size_t>(trainCount) * m_SubDim, 0.0f);
        std::vector<uint32_t> trainAssign(trainCount, 0u);
        for (uint32_t i = 0; i < trainCount; ++i) {
            const float* xp = trainPca.data() + static_cast<size_t>(i) * m_PaddedDim;
            float bestD = std::numeric_limits<float>::max();
            uint32_t bestC = 0u;
            for (uint32_t c = 0; c < m_CoarseClusters; ++c) {
                const float d = L2Sq(xp, m_CoarseCentroids.data() + static_cast<size_t>(c) * m_PaddedDim, m_PaddedDim);
                if (d < bestD) { bestD = d; bestC = c; }
            }
            trainAssign[i] = bestC;
        }

        m_PQCodebooks.assign(static_cast<size_t>(m_SubspaceCount) * m_PQCentroids * m_SubDim, 0.0f);
        for (uint32_t m = 0; m < m_SubspaceCount; ++m) {
            const uint32_t dimOff = m * m_SubDim;
            for (uint32_t i = 0; i < trainCount; ++i) {
                const float* xp = trainPca.data() + static_cast<size_t>(i) * m_PaddedDim + dimOff;
                const float* cc = m_CoarseCentroids.data() + static_cast<size_t>(trainAssign[i]) * m_PaddedDim + dimOff;
                float* dst = subTrain.data() + static_cast<size_t>(i) * m_SubDim;
                for (uint32_t d = 0; d < m_SubDim; ++d) dst[d] = xp[d] - cc[d];
            }
            std::vector<float> cb;
            TrainKMeans(subTrain, trainCount, m_SubDim, m_PQCentroids, config.MaxKMeansIters, config.Seed ^ (m * 2654435761u), cb);
            std::memcpy(m_PQCodebooks.data() + static_cast<size_t>(m) * m_PQCentroids * m_SubDim,
                        cb.data(), cb.size() * sizeof(float));
        }

        // 4. Assign every database entry to its coarse list & encode PQ residual codes.
        std::vector<uint32_t> entryCluster(entryCount, 0u);
        std::vector<uint32_t> listCounts(m_CoarseClusters, 0u);
        std::vector<uint8_t> entryCodes(static_cast<size_t>(entryCount) * m_SubspaceCount, 0u);
        std::array<float, kMaxPaddedDim> xp{};
        std::array<float, kMaxPaddedDim> res{};

        for (uint32_t i = 0; i < entryCount; ++i) {
            ProjectToPCA(normalizedFeatures.data() + static_cast<size_t>(i) * m_InputDim, xp.data());
            float bestD = std::numeric_limits<float>::max();
            uint32_t bestC = 0u;
            for (uint32_t c = 0; c < m_CoarseClusters; ++c) {
                const float d = L2Sq(xp.data(), m_CoarseCentroids.data() + static_cast<size_t>(c) * m_PaddedDim, m_PaddedDim);
                if (d < bestD) { bestD = d; bestC = c; }
            }
            entryCluster[i] = bestC;
            ++listCounts[bestC];

            const float* cc = m_CoarseCentroids.data() + static_cast<size_t>(bestC) * m_PaddedDim;
            for (uint32_t d = 0; d < m_PaddedDim; ++d) res[d] = xp[d] - cc[d];

            uint8_t* codesOut = entryCodes.data() + static_cast<size_t>(i) * m_SubspaceCount;
            for (uint32_t m = 0; m < m_SubspaceCount; ++m) {
                const float* rSub = res.data() + m * m_SubDim;
                const float* cb = m_PQCodebooks.data() + static_cast<size_t>(m) * m_PQCentroids * m_SubDim;
                float bestSubD = std::numeric_limits<float>::max();
                uint8_t bestCode = 0u;
                for (uint32_t kq = 0; kq < m_PQCentroids; ++kq) {
                    const float sd = L2Sq(rSub, cb + static_cast<size_t>(kq) * m_SubDim, m_SubDim);
                    if (sd < bestSubD) { bestSubD = sd; bestCode = static_cast<uint8_t>(kq); }
                }
                codesOut[m] = bestCode;
            }
        }

        // 5. Pack inverted lists contiguously for L1/L2-friendly sequential scan.
        m_Lists.resize(m_CoarseClusters);
        uint32_t runOff = 0u;
        for (uint32_t c = 0; c < m_CoarseClusters; ++c) {
            m_Lists[c] = { runOff, 0u };
            runOff += listCounts[c];
        }
        m_ListEntryIds.resize(entryCount);
        m_ListCodes.resize(static_cast<size_t>(entryCount) * m_SubspaceCount);
        for (uint32_t i = 0; i < entryCount; ++i) {
            const uint32_t c = entryCluster[i];
            const uint32_t dstPos = m_Lists[c].Offset + m_Lists[c].Count++;
            m_ListEntryIds[dstPos] = i;
            std::memcpy(m_ListCodes.data() + static_cast<size_t>(dstPos) * m_SubspaceCount,
                        entryCodes.data() + static_cast<size_t>(i) * m_SubspaceCount,
                        m_SubspaceCount);
        }

        m_Stats.InputDim = m_InputDim;
        m_Stats.PcaDim = m_PcaDim;
        m_Stats.PaddedDim = m_PaddedDim;
        m_Stats.SubspaceCount = m_SubspaceCount;
        m_Stats.SubDim = m_SubDim;
        m_Stats.CoarseClusters = m_CoarseClusters;
        m_Stats.EntryCount = entryCount;
        m_Stats.ExplainedVarianceRatio = explained;
        m_Stats.ResidentBytes =
            (m_Mean.size() + m_Basis.size() + m_CoarseCentroids.size() + m_PQCodebooks.size()) * sizeof(float) +
            m_Lists.size() * sizeof(InvertedListSpan) +
            m_ListEntryIds.size() * sizeof(uint32_t) +
            m_ListCodes.size() * sizeof(uint8_t);
        return true;
    }

    PoseSearchResult PoseSearchPCAPQIndex::Query(const float* qNorm,
                                                 const uint8_t* qMask,
                                                 const PoseSearchEntry* entries,
                                                 const float* normalizedFeatures,
                                                 uint32_t entryCount,
                                                 uint32_t currentClipIndex,
                                                 float currentTime,
                                                 float continuingPoseBias,
                                                 uint32_t probeClustersOverride,
                                                 uint32_t rerankTopKOverride,
                                                 bool currentMirrored,
                                                 const PoseSearchQuery* queryFilter) const noexcept {
        PoseSearchResult best{};
        if (!IsValid() || !qNorm || !entries || !normalizedFeatures || entryCount != m_Stats.EntryCount) {
            return best;
        }

        const uint32_t nprobe = std::max(1u, std::min(m_CoarseClusters,
            probeClustersOverride > 0u ? probeClustersOverride : m_Config.ProbeClusters));
        const uint32_t topK = std::max(1u, std::min(kMaxRerankTopK,
            rerankTopKOverride > 0u ? rerankTopKOverride : m_Config.RerankTopK));

        // 1. Project query to PCA space (stack buffer, zero heap allocs).
        std::array<float, kMaxPaddedDim> qPca{};
        ProjectToPCA(qNorm, qPca.data());

        // 2. Select nearest `nprobe` coarse IVF centroids.
        struct ProbePair { float Dist; uint32_t Cluster; };
        std::array<ProbePair, 32> probes{};
        const uint32_t capProbes = std::min<uint32_t>(nprobe, static_cast<uint32_t>(probes.size()));
        uint32_t numProbes = 0u;
        float worstProbe = std::numeric_limits<float>::max();

        // Compute coarse centroid distances in batches (single SIMD dispatch per tile).
        std::array<float, 256> coarseDists{};
        for (uint32_t base = 0u; base < m_CoarseClusters; base += static_cast<uint32_t>(coarseDists.size())) {
            const uint32_t batch = std::min<uint32_t>(static_cast<uint32_t>(coarseDists.size()), m_CoarseClusters - base);
            ComputeL2SqBatchSIMD(m_CoarseCentroids.data() + static_cast<size_t>(base) * m_PaddedDim,
                                 batch, m_PaddedDim, qPca.data(), coarseDists.data());
            for (uint32_t k = 0u; k < batch; ++k) {
                const uint32_t c = base + k;
                const float d = coarseDists[k];
                if (numProbes < capProbes) {
                    probes[numProbes++] = { d, c };
                    if (numProbes == capProbes) {
                        worstProbe = probes[0].Dist;
                        for (uint32_t p = 1u; p < numProbes; ++p) worstProbe = std::max(worstProbe, probes[p].Dist);
                    }
                } else if (d < worstProbe) {
                    uint32_t replaceIdx = 0u;
                    float maxD = probes[0].Dist;
                    for (uint32_t p = 1u; p < numProbes; ++p) {
                        if (probes[p].Dist > maxD) { maxD = probes[p].Dist; replaceIdx = p; }
                    }
                    probes[replaceIdx] = { d, c };
                    worstProbe = probes[0].Dist;
                    for (uint32_t p = 1u; p < numProbes; ++p) worstProbe = std::max(worstProbe, probes[p].Dist);
                }
            }
        }

        // 3. Scan probed inverted lists using stack-resident ADC distance table.
        struct Cand { float Approx; uint32_t EntryIdx; };
        std::array<Cand, kMaxRerankTopK> cands{};
        uint32_t candCount = 0u;
        uint32_t worstSlot = 0u;
        float worstApprox = std::numeric_limits<float>::max();

        // ADC LUT fits comfortably in L1 cache (max 16 * 256 * 4 = 16 KB).
        std::array<float, kMaxSubspaces * kPQCentroids> adcLut{};
        std::array<float, kMaxPaddedDim> qRes{};

        for (uint32_t p = 0; p < numProbes; ++p) {
            const uint32_t c = probes[p].Cluster;
            const auto span = m_Lists[c];
            if (span.Count == 0u) continue;
            ++best.NodesVisited;

            const float* cc = m_CoarseCentroids.data() + static_cast<size_t>(c) * m_PaddedDim;
            for (uint32_t d = 0; d < m_PaddedDim; ++d) qRes[d] = qPca[d] - cc[d];

            // Precompute asymmetric distances to each subspace's PQ centroids (batched SIMD dispatch).
            for (uint32_t m = 0; m < m_SubspaceCount; ++m) {
                const float* qrSub = qRes.data() + m * m_SubDim;
                const float* cb = m_PQCodebooks.data() + static_cast<size_t>(m) * m_PQCentroids * m_SubDim;
                float* lutRow = adcLut.data() + m * kPQCentroids;
                ComputeL2SqBatchSIMD(cb, m_PQCentroids, m_SubDim, qrSub, lutRow);
            }

            const uint32_t* ids = m_ListEntryIds.data() + span.Offset;
            const uint8_t* codes = m_ListCodes.data() + static_cast<size_t>(span.Offset) * m_SubspaceCount;
            const uint32_t M = m_SubspaceCount;
            for (uint32_t i = 0; i < span.Count; ++i) {
                const uint8_t* rowCode = codes + static_cast<size_t>(i) * M;
                float approx = 0.0f;
                for (uint32_t m = 0; m < M; ++m) {
                    approx += adcLut[m * kPQCentroids + rowCode[m]];
                }
                if (candCount < topK) {
                    cands[candCount] = { approx, ids[i] };
                    if (candCount == 0u || approx > worstApprox) { worstApprox = approx; worstSlot = candCount; }
                    ++candCount;
                } else if (approx < worstApprox) {
                    cands[worstSlot] = { approx, ids[i] };
                    worstApprox = cands[0].Approx;
                    worstSlot = 0u;
                    for (uint32_t s = 1u; s < candCount; ++s) {
                        if (cands[s].Approx > worstApprox) { worstApprox = cands[s].Approx; worstSlot = s; }
                    }
                }
            }
        }

        // 4. Exact re-ranking of top-K candidates against full unquantized feature vectors.
        best.Cost = std::numeric_limits<float>::infinity();
        const uint32_t dim = m_InputDim;
        alignas(32) std::array<float, kMaxPoseSearchFeatureDim> qMaskF{};
        bool allMaskedIn = true;
        if (qMask) {
            for (uint32_t d = 0u; d < dim; ++d) {
                const bool active = (qMask[d] != 0u);
                qMaskF[d] = active ? 1.0f : 0.0f;
                if (!active) allMaskedIn = false;
            }
        }
        for (uint32_t s = 0; s < candCount; ++s) {
            const uint32_t idx = cands[s].EntryIdx;
            const PoseSearchEntry& entry = entries[idx];
            const bool isCont = IsContinuingEntry(entry, currentClipIndex, currentTime, currentMirrored);
            if ((entry.Flags & kPoseEntryFlagBlockTransition) != 0u && !isCont) continue;
            float extraBias = 0.0f;
            if (queryFilter) {
                if (queryFilter->BranchInOnly && !isCont && (entry.Flags & kPoseEntryFlagBranchIn) == 0u) continue;
                if (queryFilter->RequireEventTag && queryFilter->DesiredEventTagHash != 0u &&
                    entry.EventTagHash != queryFilter->DesiredEventTagHash) continue;
                if ((entry.Flags & kPoseEntryFlagBranchIn) != 0u) extraBias += queryFilter->BranchInCostBias;
                if (queryFilter->DesiredEventTagHash != 0u && entry.EventTagHash == queryFilter->DesiredEventTagHash) {
                    extraBias += queryFilter->EventCostBias;
                }
            }

            const float* f = normalizedFeatures + static_cast<size_t>(idx) * dim;
            float distSq = entry.CostBias + extraBias +
                           ((qMask && !allMaskedIn)
                                ? ComputeMaskedL2SqSIMD(f, qNorm, qMaskF.data(), dim)
                                : ComputeL2SqSIMD(f, qNorm, dim));
            if (isCont) distSq += continuingPoseBias;
            ++best.CandidatesEvaluated;
            if (distSq < best.Cost) {
                best.Cost = distSq;
                best.Valid = true;
                best.Mirrored = (entry.Flags & kPoseEntryFlagMirrored) != 0u;
                best.IsBlendSpace = (entry.Flags & kPoseEntryFlagBlendSpace) != 0u;
                best.EntryIndex = idx;
                best.ClipIndex = entry.ClipIndex;
                best.SampleTime = entry.SampleTime;
                best.ParamX = entry.ParamX;
                best.ParamY = entry.ParamY;
            }
        }
        return best;
    }

    bool PoseSearchPCAPQIndex::Serialize(std::vector<uint8_t>& outBytes, std::string* outError) const {
        if (outError) outError->clear();
        if (!IsValid()) {
            if (outError) *outError = "Cannot serialize invalid PoseSearchPCAPQIndex";
            return false;
        }
        BinW w;
        w.U32(kFormatVersion);
        w.U32(m_InputDim);
        w.U32(m_PcaDim);
        w.U32(m_PaddedDim);
        w.U32(m_SubspaceCount);
        w.U32(m_SubDim);
        w.U32(m_CoarseClusters);
        w.U32(m_PQCentroids);
        w.U32(m_Stats.EntryCount);
        w.F32(m_Stats.ExplainedVarianceRatio);
        w.U32(m_Config.ProbeClusters);
        w.U32(m_Config.RerankTopK);

        w.Raw(m_Mean.data(), m_Mean.size() * sizeof(float));
        w.Raw(m_Basis.data(), m_Basis.size() * sizeof(float));
        w.Raw(m_CoarseCentroids.data(), m_CoarseCentroids.size() * sizeof(float));
        for (const auto& sp : m_Lists) { w.U32(sp.Offset); w.U32(sp.Count); }
        w.Raw(m_PQCodebooks.data(), m_PQCodebooks.size() * sizeof(float));
        w.Raw(m_ListEntryIds.data(), m_ListEntryIds.size() * sizeof(uint32_t));
        w.Raw(m_ListCodes.data(), m_ListCodes.size() * sizeof(uint8_t));
        outBytes = std::move(w.B);
        return true;
    }

    bool PoseSearchPCAPQIndex::Deserialize(std::span<const uint8_t> bytes,
                                           std::shared_ptr<PoseSearchPCAPQIndex>& outIndex,
                                           std::string* outError) {
        if (outError) outError->clear();
        auto fail = [&](const std::string& msg) {
            if (outError) *outError = msg;
            return false;
        };
        BinR r{ bytes };
        const uint32_t ver = r.U32();
        if (!r.Good || ver != kFormatVersion) return fail("Invalid PQPQ format version");

        auto idx = std::make_shared<PoseSearchPCAPQIndex>();
        idx->m_InputDim = r.U32();
        idx->m_PcaDim = r.U32();
        idx->m_PaddedDim = r.U32();
        idx->m_SubspaceCount = r.U32();
        idx->m_SubDim = r.U32();
        idx->m_CoarseClusters = r.U32();
        idx->m_PQCentroids = r.U32();
        const uint32_t entryCount = r.U32();
        const float explained = r.F32();
        idx->m_Config.ProbeClusters = r.U32();
        idx->m_Config.RerankTopK = r.U32();

        if (!r.Good || idx->m_InputDim == 0u || idx->m_PaddedDim == 0u || idx->m_PaddedDim > kMaxPaddedDim ||
            idx->m_SubspaceCount == 0u || idx->m_SubspaceCount > kMaxSubspaces ||
            idx->m_PQCentroids == 0u || idx->m_PQCentroids > kPQCentroids ||
            idx->m_CoarseClusters == 0u || entryCount == 0u) {
            return fail("Corrupt PQPQ header");
        }

        idx->m_Mean.resize(idx->m_InputDim);
        idx->m_Basis.resize(static_cast<size_t>(idx->m_PcaDim) * idx->m_InputDim);
        idx->m_CoarseCentroids.resize(static_cast<size_t>(idx->m_CoarseClusters) * idx->m_PaddedDim);
        idx->m_Lists.resize(idx->m_CoarseClusters);
        idx->m_PQCodebooks.resize(static_cast<size_t>(idx->m_SubspaceCount) * idx->m_PQCentroids * idx->m_SubDim);
        idx->m_ListEntryIds.resize(entryCount);
        idx->m_ListCodes.resize(static_cast<size_t>(entryCount) * idx->m_SubspaceCount);

        r.Raw(idx->m_Mean.data(), idx->m_Mean.size() * sizeof(float));
        r.Raw(idx->m_Basis.data(), idx->m_Basis.size() * sizeof(float));
        r.Raw(idx->m_CoarseCentroids.data(), idx->m_CoarseCentroids.size() * sizeof(float));
        for (auto& sp : idx->m_Lists) { sp.Offset = r.U32(); sp.Count = r.U32(); }
        r.Raw(idx->m_PQCodebooks.data(), idx->m_PQCodebooks.size() * sizeof(float));
        r.Raw(idx->m_ListEntryIds.data(), idx->m_ListEntryIds.size() * sizeof(uint32_t));
        r.Raw(idx->m_ListCodes.data(), idx->m_ListCodes.size() * sizeof(uint8_t));
        if (!r.Good) return fail("Truncated PQPQ payload");

        idx->m_Stats.InputDim = idx->m_InputDim;
        idx->m_Stats.PcaDim = idx->m_PcaDim;
        idx->m_Stats.PaddedDim = idx->m_PaddedDim;
        idx->m_Stats.SubspaceCount = idx->m_SubspaceCount;
        idx->m_Stats.SubDim = idx->m_SubDim;
        idx->m_Stats.CoarseClusters = idx->m_CoarseClusters;
        idx->m_Stats.EntryCount = entryCount;
        idx->m_Stats.ExplainedVarianceRatio = explained;
        idx->m_Stats.ResidentBytes = bytes.size();
        outIndex = std::move(idx);
        return true;
    }

    bool PoseSearchDatabase::BuildPCAPQIndex(std::string* outError) {
        if (m_Entries.empty() || m_FeatureDim == 0u || m_NormalizedFeatures.size() != m_Entries.size() * m_FeatureDim) {
            if (outError) *outError = "Cannot build PCA_PQ index on empty or invalid PoseSearchDatabase";
            return false;
        }
        auto idx = std::make_shared<PoseSearchPCAPQIndex>();
        if (!idx->Build(m_NormalizedFeatures,
                        static_cast<uint32_t>(m_Entries.size()),
                        m_FeatureDim,
                        PoseSearchPCAPQConfig{},
                        outError)) {
            return false;
        }
        m_PCAPQIndex = std::move(idx);
        m_IndexMode = PoseSearchIndexMode::PCA_PQ;
        UpdateTelemetryAccounting();
        return true;
    }

} // namespace Kite
