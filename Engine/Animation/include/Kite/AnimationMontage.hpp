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
#include <Kite/AnimationDefinition.hpp>
#include <Kite/CryptoHash.hpp>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace Kite {

    inline constexpr char kAnimationMontageKTDCDomain[4] = { 'M', 'N', 'T', 'G' };
    inline constexpr char kAnimationMontageSectionFourCC[4] = { 'M', 'N', 'T', 'G' };
    inline constexpr uint32_t kAnimationMontageSchemaVersion = 1u;

    struct AnimationNotifyStateDefinition {
        AnimationId Id;
        std::string NotifyName;
        float StartTime = 0.0f;
        float EndTime = 0.0f;
        std::string StringParam;
        float FloatParam = 0.0f;
        int32_t IntParam = 0;
        bool BranchingPoint = false;

        KITE_API bool Validate(float maxDuration = 0.0f, std::vector<std::string>* outErrors = nullptr) const;
    };

    struct MontageSectionDefinition {
        AnimationId Id;
        std::string Name;
        float StartTime = 0.0f;
        float EndTime = 0.0f;
        std::string NextSectionName;
        bool Loop = false;
        TransitionBlendMode BlendMode = TransitionBlendMode::Inertialize;
        float BlendInSeconds = 0.08f;

        KITE_API bool Validate(float maxDuration = 0.0f, std::vector<std::string>* outErrors = nullptr) const;
    };

    struct AnimationMontageDefinition {
        uint32_t SchemaVersion = 1u;
        AnimationId Id;
        std::string Name;
        std::string SkeletonRef;
        std::string CompatibilitySignature;
        std::string ClipRef;
        std::string SlotName = "DefaultSlot";
        float BlendInSeconds = 0.12f;
        float BlendOutSeconds = 0.15f;
        TransitionBlendMode BlendMode = TransitionBlendMode::Inertialize;
        float PlayRate = 1.0f;
        int32_t Priority = 0;
        bool RootMotionDominance = true;
        std::vector<MontageSectionDefinition> Sections;
        std::vector<AnimationNotifyStateDefinition> NotifyStates;
        std::vector<MotionWarpWindowDefinition> MotionWarpWindows;

        KITE_API bool Validate(std::vector<std::string>* outErrors = nullptr) const;
    };

    /// Immutable compiled animation montage asset compiled from AnimationMontageDefinition or deserialized from KTDC MNTG.
    class CompiledMontage {
    public:
        AnimationId Id;
        std::string Name;
        std::string CompatibilitySignature;
        std::string SlotName = "DefaultSlot";
        std::string ClipRef;
        std::shared_ptr<const AnimationClip> Clip;
        std::vector<int> BoneToChannel;
        int LocomotionBoneIndex = -1;
        BoneTransform LocomotionBindTransform;
        glm::mat4 LocomotionParentBindGlobal{ 1.0f };
        glm::mat4 LocomotionParentBindGlobalInv{ 1.0f };
        glm::quat LocomotionParentBindRot{ 1.0f, 0.0f, 0.0f, 0.0f };
        float Duration = 0.0f;
        float BlendInSeconds = 0.12f;
        float BlendOutSeconds = 0.15f;
        TransitionBlendMode BlendMode = TransitionBlendMode::Inertialize;
        float PlayRate = 1.0f;
        int32_t Priority = 0;
        bool RootMotionDominance = true;
        std::vector<MontageSectionDefinition> Sections;
        std::vector<AnimationNotifyStateDefinition> NotifyStates;
        std::vector<MotionWarpWindowDefinition> MotionWarpWindows;

        KITE_API int32_t FindSectionIndex(const std::string& name) const noexcept;

        KITE_API static bool BuildFromDefinition(const AnimationMontageDefinition& def,
                                                 const Skeleton& rig,
                                                 std::shared_ptr<const AnimationClip> clip,
                                                 std::shared_ptr<CompiledMontage>& outMontage,
                                                 std::string* outError = nullptr);

        KITE_API bool SerializeToKTDC(const SHA256Digest& productKey,
                                      std::vector<uint8_t>& outBytes,
                                      std::string* outError = nullptr) const;

        KITE_API static bool DeserializeFromKTDC(std::span<const uint8_t> bytes,
                                                 std::shared_ptr<CompiledMontage>& outMontage,
                                                 std::string* outError = nullptr);
    };

} // namespace Kite
