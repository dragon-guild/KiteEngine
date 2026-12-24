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
#include <Kite/PoseSearchDatabase.hpp>
#include <Kite/PoseSearchSchema.hpp>
#include <Kite/Skeleton.hpp>
#include <glm/glm.hpp>
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace Kite {

    inline constexpr uint32_t kMaxPoseHistorySamples = 64u;
    inline constexpr uint32_t kMaxPoseHistoryTrackedBones = kMaxPoseSearchBones;

    struct PoseHistorySample {
        double Timestamp = 0.0;
        glm::vec3 ActorWorldPos{ 0.0f };
        glm::vec2 ActorWorldFwdXZ{ 0.0f, 1.0f };
        std::array<glm::vec3, kMaxPoseHistoryTrackedBones> BoneLocalPos{};
        std::array<glm::vec2, kMaxPoseHistoryTrackedBones> BoneLocalHeadingXZ{};
    };

    /// Fixed-capacity zero-allocation ring buffer storing past character trajectory
    /// and tracked bone transforms inside AnimatorInstanceState (PoseHistory PoseVM node).
    class PoseHistoryBuffer {
    public:
        PoseHistoryBuffer() = default;

        KITE_API void Configure(const Skeleton& rig,
                                std::span<const std::string> trackedBoneNames,
                                float maxHistorySeconds = 1.5f,
                                float sampleRateHz = 30.0f);

        KITE_API void ConfigureFromSchema(const Skeleton& rig,
                                          const PoseSearchSchemaDefinition& schema,
                                          float maxHistorySeconds = 1.5f,
                                          float sampleRateHz = 30.0f);

        KITE_API void Reset() noexcept;

        KITE_API void Record(double graphTime,
                             const AnimationPose& localPose,
                             const Skeleton& rig,
                             const std::vector<size_t>& evalOrder,
                             const glm::vec3& actorWorldPos,
                             const glm::vec2& actorWorldFwdXZ,
                             std::vector<glm::mat4>& scratchGlobals) noexcept;

        KITE_API bool SamplePastTrajectoryAt(float negativeOffsetSeconds,
                                             glm::vec2& outLocalPosXZ,
                                             glm::vec2& outLocalFwdXZ) const noexcept;

        KITE_API bool SampleBonePosAndVel(uint32_t trackedIdx,
                                          glm::vec3& outPos,
                                          glm::vec3& outVel,
                                          glm::vec2& outHeadingXZ) const noexcept;

        KITE_API bool PopulateQueryFromHistory(const PoseSearchSchemaDefinition& schema,
                                               PoseSearchQuery& ioQuery) const noexcept;

        uint32_t GetSampleCount() const noexcept { return m_SampleCount; }
        uint32_t GetTrackedBoneCount() const noexcept { return m_TrackedBoneCount; }
        float GetMaxHistorySeconds() const noexcept { return m_MaxHistorySeconds; }
        bool IsConfigured() const noexcept { return m_Configured; }
        int32_t FindTrackedBoneSlot(const std::string& boneName) const noexcept;

    private:
        const PoseHistorySample& GetChronologicalSample(uint32_t indexFromOldest) const noexcept;
        const PoseHistorySample& GetLatestSample() const noexcept;

        bool m_Configured = false;
        float m_MaxHistorySeconds = 1.5f;
        float m_MinSampleInterval = 1.0f / 30.0f;
        uint32_t m_TrackedBoneCount = 0u;
        std::array<int32_t, kMaxPoseHistoryTrackedBones> m_TrackedBoneIndices{};
        std::array<std::string, kMaxPoseHistoryTrackedBones> m_TrackedBoneNames{};
        std::array<glm::mat3, kMaxPoseHistoryTrackedBones> m_TrackedBindRotInv{};
        std::vector<uint32_t> m_TrackedAncestorChain;
        std::vector<int32_t> m_BoneParentIds;

        std::array<PoseHistorySample, kMaxPoseHistorySamples> m_Ring{};
        uint32_t m_WriteHead = 0u;
        uint32_t m_SampleCount = 0u;
        double m_LastRecordedTime = -1e9;
    };

} // namespace Kite
