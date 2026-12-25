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
#include <Kite/AnimationDefinition.hpp>
#include <Kite/CryptoHash.hpp>
#include <Kite/PoseSearchSchema.hpp>
#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace Kite {

    class PoseSearchDatabase;

    inline constexpr char kPoseSearchNormSetKTDCDomain[4] = { 'P', 'S', 'N', 'S' };
    inline constexpr char kPoseSearchNormSetSectionFourCC[4] = { 'N', 'S', 'E', 'T' };
    inline constexpr uint32_t kPoseSearchNormSetBinaryVersion = 1u;

    struct PoseSearchNormalizationSetDefinition {
        uint32_t SchemaVersion = 1u;
        AnimationId Id;
        std::string Name = "PoseSearchNormalizationSet";
        std::string SkeletonRef;
        std::string SchemaRef;
        std::string CompatibilitySignature;
        std::vector<std::string> DatabaseRefs;

        KITE_API bool Validate(std::vector<std::string>* outErrors = nullptr) const;
    };

    /// Shared normalization parameters computed across the union of member PoseSearchDatabases.
    /// Allows costs returned by different databases to be compared on a single scale.
    struct PoseSearchNormalizationStats {
        uint32_t FeatureDim = 0u;
        std::array<float, kMaxPoseSearchFeatureDim> FeatureMeans{};
        std::array<float, kMaxPoseSearchFeatureDim> FeatureInvStdWeight{};
        uint64_t TotalSampleCount = 0u;
        bool Valid = false;
    };

    class PoseSearchNormalizationSet {
    public:
        PoseSearchNormalizationSet() = default;

        KITE_API static bool ComputeSharedStats(
            const std::vector<std::shared_ptr<const PoseSearchDatabase>>& databases,
            PoseSearchNormalizationStats& outStats,
            std::string* outError = nullptr);

        KITE_API static std::shared_ptr<PoseSearchNormalizationSet> Create(
            const PoseSearchNormalizationSetDefinition& def,
            const PoseSearchNormalizationStats& stats);

        KITE_API bool SerializeToKTDC(const SHA256Digest& productKey,
                                      std::vector<uint8_t>& outBytes,
                                      std::string* outError = nullptr) const;

        KITE_API static bool DeserializeFromKTDC(std::span<const uint8_t> bytes,
                                                 std::shared_ptr<PoseSearchNormalizationSet>& outSet,
                                                 std::string* outError = nullptr);

        const PoseSearchNormalizationSetDefinition& GetDefinition() const noexcept { return m_Def; }
        const PoseSearchNormalizationStats& GetStats() const noexcept { return m_Stats; }
        const std::string& GetName() const noexcept { return m_Def.Name; }
        const std::string& GetCompatibilitySignature() const noexcept { return m_Def.CompatibilitySignature; }
        const std::vector<std::string>& GetDatabaseRefs() const noexcept { return m_Def.DatabaseRefs; }
        bool HasValidStats() const noexcept { return m_Stats.Valid && m_Stats.FeatureDim > 0u; }

    private:
        PoseSearchNormalizationSetDefinition m_Def{};
        PoseSearchNormalizationStats m_Stats{};
    };

} // namespace Kite
