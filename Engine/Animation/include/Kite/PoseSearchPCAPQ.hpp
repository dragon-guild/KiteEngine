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
#include <Kite/PoseSearchDatabase.hpp>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace Kite {

    struct PoseSearchPCAPQConfig {
        float TargetVarianceRatio = 0.97f;
        uint32_t SubspaceCount = 8u;
        uint32_t CoarseClusters = 256u;
        uint32_t ProbeClusters = 8u;
        uint32_t RerankTopK = 32u;
        uint32_t MaxKMeansIters = 8u;
        uint32_t MaxTrainingSamples = 4096u;
        uint32_t Seed = 0x9E3779B9u;
    };

    struct PoseSearchPCAPQStats {
        uint32_t InputDim = 0u;
        uint32_t PcaDim = 0u;
        uint32_t PaddedDim = 0u;
        uint32_t SubspaceCount = 0u;
        uint32_t SubDim = 0u;
        uint32_t CoarseClusters = 0u;
        uint32_t EntryCount = 0u;
        float ExplainedVarianceRatio = 0.0f;
        uint64_t ResidentBytes = 0u;
    };

    /// Optional PCA dimensionality reduction + IVF-PQ (residual 8-bit ADC) approximate nearest-neighbor
    /// index for large PoseSearchDatabase assets (> 50,000 poses).
    /// All Query() calls are strictly zero-allocation.
    class PoseSearchPCAPQIndex {
    public:
        static constexpr uint32_t kFormatVersion = 1u;
        static constexpr uint32_t kPQCentroids = 256u;
        static constexpr uint32_t kMaxSubspaces = 16u;
        static constexpr uint32_t kMaxPaddedDim = 64u;
        static constexpr uint32_t kMaxRerankTopK = 128u;

        PoseSearchPCAPQIndex() = default;

        KITE_API bool Build(std::span<const float> normalizedFeatures,
                            uint32_t entryCount,
                            uint32_t featureDim,
                            const PoseSearchPCAPQConfig& config = {},
                            std::string* outError = nullptr);

        /// Zero-allocation approximate search with exact top-K feature re-ranking.
        KITE_API PoseSearchResult Query(const float* qNorm,
                                        const uint8_t* qMask,
                                        const PoseSearchEntry* entries,
                                        const float* normalizedFeatures,
                                        uint32_t entryCount,
                                        uint32_t currentClipIndex,
                                        float currentTime,
                                        float continuingPoseBias,
                                        uint32_t probeClustersOverride = 0u,
                                        uint32_t rerankTopKOverride = 0u,
                                        bool currentMirrored = false,
                                        const PoseSearchQuery* queryFilter = nullptr) const noexcept;

        KITE_API bool Serialize(std::vector<uint8_t>& outBytes, std::string* outError = nullptr) const;

        KITE_API static bool Deserialize(std::span<const uint8_t> bytes,
                                         std::shared_ptr<PoseSearchPCAPQIndex>& outIndex,
                                         std::string* outError = nullptr);

        const PoseSearchPCAPQStats& GetStats() const noexcept { return m_Stats; }
        bool IsValid() const noexcept { return m_Stats.EntryCount > 0u && m_Stats.PaddedDim > 0u && !m_CoarseCentroids.empty(); }

    private:
        struct InvertedListSpan {
            uint32_t Offset = 0u;
            uint32_t Count = 0u;
        };

        void ProjectToPCA(const float* x, float* outPca) const noexcept;
        void TrainKMeans(const std::vector<float>& data,
                         uint32_t numPoints,
                         uint32_t dim,
                         uint32_t numClusters,
                         uint32_t maxIters,
                         uint32_t seed,
                         std::vector<float>& outCentroids) const;

        PoseSearchPCAPQConfig m_Config{};
        PoseSearchPCAPQStats m_Stats{};

        uint32_t m_InputDim = 0u;
        uint32_t m_PcaDim = 0u;
        uint32_t m_PaddedDim = 0u;
        uint32_t m_SubspaceCount = 0u;
        uint32_t m_SubDim = 0u;
        uint32_t m_CoarseClusters = 0u;
        uint32_t m_PQCentroids = kPQCentroids;

        // PCA model: mean[m_InputDim], basis[m_PcaDim * m_InputDim] (row-major eigenvectors).
        std::vector<float> m_Mean;
        std::vector<float> m_Basis;

        // Coarse IVF centroids: [m_CoarseClusters * m_PaddedDim].
        std::vector<float> m_CoarseCentroids;
        std::vector<InvertedListSpan> m_Lists;

        // Residual PQ codebooks: [m_SubspaceCount * m_PQCentroids * m_SubDim].
        std::vector<float> m_PQCodebooks;

        // Inverted-list flat packed data (cache-friendly sequential scan).
        std::vector<uint32_t> m_ListEntryIds; // [entryCount]
        std::vector<uint8_t> m_ListCodes;     // [entryCount * m_SubspaceCount]
    };

} // namespace Kite
