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
#include <Kite/AnimationClip.hpp>
#include <Kite/PoseSearchSchema.hpp>
#include <Kite/Skeleton.hpp>
#include <glm/glm.hpp>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace Kite {

    struct PoseSearchInteractionPairDef {
        std::string PairId;
        std::string ActorAClipRef;
        std::string ActorBClipRef;
        std::shared_ptr<const AnimationClip> ActorAClip;
        std::shared_ptr<const AnimationClip> ActorBClip;
        float CostBias = 0.0f;
        float SampleRate = 30.0f;
        glm::vec3 InitialActorBOffsetLocal{ 0.0f, 0.0f, 1.5f };
        float InitialActorBYawOffsetRad = 3.14159265f; // Facing Initiator by default
    };

    struct PoseSearchInteractionQuery {
        glm::vec3 ActorBRelativePos{ 0.0f, 0.0f, 1.5f };      // ActorB origin in ActorA local space
        glm::vec2 ActorBRelativeHeadingXZ{ 0.0f, -1.0f };     // ActorB forward XZ in ActorA local space
        glm::vec3 ActorAVelocityLocal{ 0.0f };                // ActorA root velocity in ActorA local space
        glm::vec3 ActorBVelocityLocal{ 0.0f };                // ActorB root velocity in ActorA local space
        float DesiredPhase = -1.0f;                           // < 0 disables phase matching
        float PositionWeight = 2.0f;
        float HeadingWeight = 1.5f;
        float VelocityWeight = 0.75f;
        float PhaseWeight = 0.5f;
    };

    struct PoseSearchInteractionResult {
        bool Valid = false;
        uint32_t PairIndex = 0u;
        uint32_t ActorAClipIndex = 0u;
        uint32_t ActorBClipIndex = 0u;
        std::string_view ActorAClipRef;
        std::string_view ActorBClipRef;
        float SharedTime = 0.0f;
        float PairDuration = 0.0f;
        float Cost = 0.0f;
        glm::vec3 SampledActorBRelPos{ 0.0f };
        glm::vec2 SampledActorBRelHeadingXZ{ 0.0f, -1.0f };
        float SampledActorBYawOffsetRad = 0.0f;
        uint32_t CandidatesEvaluated = 0u;
    };

    /// Dual-actor synchronized Motion Matching database (UE5.5 Interaction Motion Matching).
    /// Indexes paired (Initiator, Responder) clips by relative actor transform, heading, root velocities,
    /// and shared clip phase. QuerySynchronized() performs zero heap allocations.
    class PoseSearchInteractionDatabase {
    public:
        PoseSearchInteractionDatabase() = default;

        KITE_API bool BuildFromPairs(const Skeleton& rigA,
                                     const Skeleton& rigB,
                                     const std::vector<PoseSearchInteractionPairDef>& pairs,
                                     std::string* outError = nullptr,
                                     const PoseSearchSchemaDefinition* optionalSchema = nullptr);

        /// Zero-allocation synchronized dual-actor search returning (ActorA_Clip, ActorB_Clip, SharedTime).
        KITE_API PoseSearchInteractionResult QuerySynchronized(const PoseSearchInteractionQuery& query,
                                                               uint32_t currentPairIndex = UINT32_MAX,
                                                               float currentTime = 0.0f,
                                                               float continuingBias = -0.15f) const noexcept;

        size_t GetPairCount() const noexcept { return m_Pairs.size(); }
        size_t GetSampleCount() const noexcept { return m_Samples.size(); }
        const std::vector<PoseSearchInteractionPairDef>& GetPairs() const noexcept { return m_Pairs; }

    private:
        struct InteractionSample {
            uint32_t PairIndex = 0u;
            float SampleTime = 0.0f;
            float Duration = 0.0f;
            float Phase = 0.0f;
            float CostBias = 0.0f;
            glm::vec3 ActorBRelPos{ 0.0f };
            glm::vec2 ActorBRelHeadingXZ{ 0.0f, -1.0f };
            float ActorBRelYawRad = 0.0f;
            glm::vec3 ActorAVelLocal{ 0.0f };
            glm::vec3 ActorBVelLocal{ 0.0f };
        };

        std::vector<PoseSearchInteractionPairDef> m_Pairs;
        std::vector<InteractionSample> m_Samples;
        float m_SchemaPosWeightScale = 1.0f;
        float m_SchemaHeadingWeightScale = 1.0f;
    };

} // namespace Kite
