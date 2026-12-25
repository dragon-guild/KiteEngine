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
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace Kite {

    inline constexpr char kPoseSearchSchemaKTDCDomain[4] = { 'P', 'S', 'S', 'C' };
    inline constexpr char kPoseSearchSchemaSectionFourCC[4] = { 'S', 'C', 'H', 'M' };
    inline constexpr uint32_t kPoseSearchSchemaBinaryVersion = 1u;
    inline constexpr uint32_t kMaxPoseSearchTrajectorySamples = 8u;
    inline constexpr uint32_t kMaxPoseSearchBones = 8u;
    inline constexpr uint32_t kMaxPoseSearchFeatureDim = 64u;

    enum class PoseSearchNormalizationMode : uint32_t {
        BoundedZScore = 0,
        PhysicalUnits = 1
    };

    enum class PoseSearchChannelKind : uint32_t {
        TrajectoryPosition = 0,
        TrajectoryFacing = 1,
        BonePosition = 2,
        BoneVelocity = 3,
        BoneHeading = 4,
        Phase = 5,
        RelativeActorPosition = 6,
        RelativeActorHeading = 7,
        TrajectoryVelocity = 8
    };

    enum class PoseSearchInteractionRole : uint32_t {
        None = 0,
        Initiator = 1,
        Responder = 2
    };

    struct PoseSearchChannelDef {
        PoseSearchChannelKind Kind = PoseSearchChannelKind::TrajectoryPosition;
        float TimeOffset = 0.0f; // Negative = past, positive = future (Trajectory channels)
        std::string BoneName;    // Used by Bone channels
        float Weight = 1.0f;
        float MinStdDev = 0.0f;  // 0 = use kind default floor
        PoseSearchInteractionRole InteractionRole = PoseSearchInteractionRole::None;

        KITE_API uint32_t GetDimCount() const noexcept;
        KITE_API float GetEffectiveMinStdDev() const noexcept;
        KITE_API bool IsTrajectoryChannel() const noexcept;
        KITE_API bool IsInteractionChannel() const noexcept;
    };

    struct PoseSearchSchemaDefinition {
        uint32_t SchemaVersion = 1u;
        AnimationId Id;
        std::string Name = "PoseSearchSchema";
        std::string SkeletonRef;
        std::string CompatibilitySignature;
        PoseSearchNormalizationMode NormalizationMode = PoseSearchNormalizationMode::BoundedZScore;
        std::vector<PoseSearchChannelDef> Channels;

        KITE_API uint32_t ComputeTotalFeatureDim() const noexcept;
        KITE_API uint32_t ComputeTrajectoryFeatureDim() const noexcept;
        KITE_API bool Validate(std::vector<std::string>* outErrors = nullptr) const;

        KITE_API static PoseSearchSchemaDefinition CreateLegacyM38Schema(
            const std::string& pelvisBone = "Hips",
            const std::string& leftFootBone = "LeftFoot",
            const std::string& rightFootBone = "RightFoot",
            float trajWeight = 1.5f,
            float poseWeight = 1.0f,
            float velWeight = 0.75f);

        KITE_API static PoseSearchSchemaDefinition CreateDefaultPastFutureSchema(
            const std::string& pelvisBone = "pelvis",
            const std::string& leftFootBone = "foot_l",
            const std::string& rightFootBone = "foot_r");

        KITE_API bool SerializeToKTDC(const SHA256Digest& productKey,
                                      std::vector<uint8_t>& outBytes,
                                      std::string* outError = nullptr) const;

        KITE_API static bool DeserializeFromKTDC(std::span<const uint8_t> bytes,
                                                 PoseSearchSchemaDefinition& outDef,
                                                 std::string* outError = nullptr);
    };

    KITE_API const char* PoseSearchNormalizationModeToString(PoseSearchNormalizationMode mode) noexcept;
    KITE_API PoseSearchNormalizationMode PoseSearchNormalizationModeFromString(std::string_view s) noexcept;
    KITE_API const char* PoseSearchChannelKindToString(PoseSearchChannelKind kind) noexcept;
    KITE_API bool PoseSearchChannelKindFromString(std::string_view s, PoseSearchChannelKind& outKind) noexcept;
    KITE_API const char* PoseSearchInteractionRoleToString(PoseSearchInteractionRole role) noexcept;
    KITE_API PoseSearchInteractionRole PoseSearchInteractionRoleFromString(std::string_view s) noexcept;

} // namespace Kite
