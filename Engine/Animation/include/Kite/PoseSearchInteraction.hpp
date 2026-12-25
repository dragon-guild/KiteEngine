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
#include <Kite/CryptoHash.hpp>
#include <Kite/PoseSearchSchema.hpp>
#include <Kite/Skeleton.hpp>
#include <glm/glm.hpp>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Kite {

    inline constexpr char kPoseSearchInteractionKTDCDomain[4] = { 'P', 'S', 'I', 'N' };
    inline constexpr char kPoseSearchInteractionSectionFourCC[4] = { 'P', 'S', 'I', 'N' };
    inline constexpr uint32_t kPoseSearchInteractionSchemaVersion = 1u;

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

    /// M64B-D0.1: First-class asset definition for PoseSearchInteractionDatabase (.kiteasset / KTDC PSIN).
    struct PoseSearchInteractionDatabaseDefinition {
        uint32_t SchemaVersion = 1u;
        AnimationId Id;
        std::string Name = "PoseSearchInteractionDatabase";
        std::string SkeletonARef;
        std::string SkeletonBRef;
        std::string SchemaRef;
        std::string CompatibilitySignatureA;
        std::string CompatibilitySignatureB;
        std::vector<PoseSearchInteractionPairDef> Pairs;

        KITE_API bool Validate(std::vector<std::string>* outErrors = nullptr) const;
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
    /// Indexes paired (Initiator, Responder) clips with a balanced 5D KD-Tree over relative
    /// (ActorBRelPos.xyz, ActorBRelHeadingXZ.xy). QuerySynchronized() performs zero heap allocations.
    class PoseSearchInteractionDatabase {
    public:
        PoseSearchInteractionDatabase() = default;

        KITE_API bool BuildFromPairs(const Skeleton& rigA,
                                     const Skeleton& rigB,
                                     const std::vector<PoseSearchInteractionPairDef>& pairs,
                                     std::string* outError = nullptr,
                                     const PoseSearchSchemaDefinition* optionalSchema = nullptr);

        /// Zero-allocation KD-Tree accelerated synchronized dual-actor search.
        KITE_API PoseSearchInteractionResult QuerySynchronized(const PoseSearchInteractionQuery& query,
                                                               uint32_t currentPairIndex = UINT32_MAX,
                                                               float currentTime = 0.0f,
                                                               float continuingBias = -0.15f) const noexcept;

        /// Zero-allocation linear reference search (for exactness verification).
        KITE_API PoseSearchInteractionResult QuerySynchronizedLinear(const PoseSearchInteractionQuery& query,
                                                                     uint32_t currentPairIndex = UINT32_MAX,
                                                                     float currentTime = 0.0f,
                                                                     float continuingBias = -0.15f) const noexcept;

        KITE_API bool SerializeToKTDC(const SHA256Digest& productKey,
                                      std::vector<uint8_t>& outBytes,
                                      std::string* outError = nullptr) const;

        KITE_API static bool DeserializeFromKTDC(std::span<const uint8_t> bytes,
                                                 std::shared_ptr<PoseSearchInteractionDatabase>& outDb,
                                                 std::string* outError = nullptr);

        void SetMetadata(const PoseSearchInteractionDatabaseDefinition& def) {
            m_Name = def.Name;
            m_CompatibilitySignatureA = def.CompatibilitySignatureA;
            m_CompatibilitySignatureB = def.CompatibilitySignatureB;
        }
        const std::string& GetName() const noexcept { return m_Name; }
        const std::string& GetCompatibilitySignatureA() const noexcept { return m_CompatibilitySignatureA; }
        const std::string& GetCompatibilitySignatureB() const noexcept { return m_CompatibilitySignatureB; }
        size_t GetPairCount() const noexcept { return m_Pairs.size(); }
        size_t GetSampleCount() const noexcept { return m_Samples.size(); }
        size_t GetKDNodeCount() const noexcept { return m_KDNodes.size(); }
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

        struct KDNode {
            uint32_t SplitDim = 0u;
            float SplitValue = 0.0f;
            int32_t LeftChild = -1;
            int32_t RightChild = -1;
            uint32_t FirstSample = 0u;
            uint32_t SampleCount = 0u;
            bool IsLeaf() const noexcept { return LeftChild < 0 && RightChild < 0; }
        };

        void BuildKDTree() noexcept;
        void BuildKDNodeRecursive(int32_t nodeIdx, uint32_t first, uint32_t count);
        static float GetSampleCoord5D(const InteractionSample& s, uint32_t dim) noexcept;

        std::string m_Name = "PoseSearchInteractionDatabase";
        std::string m_CompatibilitySignatureA;
        std::string m_CompatibilitySignatureB;
        std::vector<PoseSearchInteractionPairDef> m_Pairs;
        std::vector<InteractionSample> m_Samples;
        std::vector<KDNode> m_KDNodes;
        float m_MinSampleCostBias = 0.0f;
        float m_SchemaPosWeightScale = 1.0f;
        float m_SchemaHeadingWeightScale = 1.0f;
    };

} // namespace Kite
