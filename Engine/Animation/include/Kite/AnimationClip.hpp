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
#include <Kite/Skeleton.hpp>
#include <Kite/AnimationPose.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <string>
#include <vector>
#include <unordered_map>
#include <memory>
#include <cstdint>

namespace Kite {

    class QuantizedAnimationClip;

    using AnimationId = std::string;

    enum class AnimationInterpolation : uint32_t { Step = 0, Linear = 1, CubicSpline = 2, StepNext = 3 };

    struct AnimationEventDefinition {
        AnimationId Id;
        std::string Name;
        float Time = 0.0f; // Seconds
        std::string StringParam;
        float FloatParam = 0.0f;
        int32_t IntParam = 0;
        std::string JointRef;

        KITE_API bool Validate(float clipDuration = 0.0f, std::vector<std::string>* outErrors = nullptr) const;
    };

    struct SyncMarkerDefinition {
        AnimationId Id;
        std::string Name;
        float Time = 0.0f; // Seconds

        KITE_API bool Validate(float clipDuration = 0.0f, std::vector<std::string>* outErrors = nullptr) const;
    };

    struct MotionWarpWindowDefinition {
        AnimationId Id;
        std::string WindowName;
        std::string WarpTargetName;
        float StartTime = 0.0f;
        float EndTime = 0.0f;
        bool WarpTranslation = true;
        bool WarpRotation = true;
        bool WarpVertical = false;
        float MaxTranslationSpeed = 0.0f;
        float MaxYawRateRadians = 0.0f;
        float WarpWeight = 1.0f;

        KITE_API bool Validate(float clipDuration = 0.0f, std::vector<std::string>* outErrors = nullptr) const;
    };

    enum class PoseSearchWindowKind : uint32_t {
        BlockTransition = 0,
        ModifyCost = 1,
        BranchIn = 2,
        Event = 3
    };

    inline constexpr uint32_t HashPoseSearchTag(std::string_view tag) noexcept {
        if (tag.empty()) return 0u;
        uint32_t h = 2166136261u;
        for (char c : tag) {
            h ^= static_cast<uint32_t>(static_cast<unsigned char>(c));
            h *= 16777619u;
        }
        return (h == 0u) ? 1u : h;
    }

    struct PoseSearchWindowDefinition {
        AnimationId Id;
        PoseSearchWindowKind Kind = PoseSearchWindowKind::BlockTransition;
        float StartTime = 0.0f;
        float EndTime = 0.0f;
        float CostBias = 0.0f;
        std::string Tag;

        KITE_API bool Validate(float clipDuration = 0.0f, std::vector<std::string>* outErrors = nullptr) const;
    };

    enum class RootMotionMode : uint32_t {
        None = 0,
        RootBone = 1,
        LocomotionBone = 2
    };

    struct RootMotionConfig {
        RootMotionMode Mode = RootMotionMode::None;
        std::string LocomotionBone;
        bool ExtractTranslationX = false;
        bool ExtractTranslationY = false;
        bool ExtractTranslationZ = false;
        bool ExtractYaw = false;

        bool Validate(std::vector<std::string>* outErrors = nullptr) const;
    };

    struct RootMotionDelta {
        glm::vec3 LocalTranslation{ 0.0f };
        float YawRadians = 0.0f;
        bool HasMotion = false;
    };

    template<typename T>
    struct Keyframe {
        float TimeStamp = 0.0f; // In seconds
        T Value{};
        glm::vec4 InTangent{0}, OutTangent{0}; // xyz vectors, xyzw quaternion derivatives
    };

    struct ChannelKeyCursor {
        uint32_t PosKey = 0;
        uint32_t RotKey = 0;
        uint32_t ScaleKey = 0;
    };

    struct CurveKeyCursor {
        uint32_t Key = 0;
    };

    struct AnimationFloatCurve {
        AnimationId Id;
        std::string Name;
        AnimationInterpolation Interpolation = AnimationInterpolation::Linear;
        std::vector<Keyframe<float>> Keys;

        KITE_API float Evaluate(float time) const;
        KITE_API float Evaluate(float time, CurveKeyCursor& cursor) const;
        KITE_API bool Validate(float clipDuration = 0.0f, std::vector<std::string>* outErrors = nullptr) const;
    };

    struct AnimationChannel {
        std::string BoneName;
        int BoneIndex = -1; // Cached index in Skeleton

        AnimationInterpolation PositionsInterpolation = AnimationInterpolation::Linear;
        AnimationInterpolation RotationsInterpolation = AnimationInterpolation::Linear;
        AnimationInterpolation ScalesInterpolation = AnimationInterpolation::Linear;
        std::vector<Keyframe<glm::vec3>> Positions;
        std::vector<Keyframe<glm::quat>> Rotations;
        std::vector<Keyframe<glm::vec3>> Scales;

        glm::vec3 InterpolatePosition(float time) const;
        glm::quat InterpolateRotation(float time) const;
        glm::vec3 InterpolateScale(float time) const;
        glm::vec3 InterpolatePosition(float time, uint32_t& cursor) const;
        glm::quat InterpolateRotation(float time, uint32_t& cursor) const;
        glm::vec3 InterpolateScale(float time, uint32_t& cursor) const;
        glm::mat4 EvaluateTransform(float time) const;
        BoneTransform EvaluateBoneTransform(float time) const;
        BoneTransform EvaluateBoneTransform(float time, const BoneTransform& bind) const;
        BoneTransform EvaluateBoneTransform(float time, const BoneTransform& bind, ChannelKeyCursor& cursor) const;
    };

    class AnimationClip {
    public:
        AnimationClip() = default;
        AnimationClip(std::string name, float duration, float ticksPerSecond = 30.0f)
            : m_Name(std::move(name)), m_Duration(duration), m_TicksPerSecond(ticksPerSecond) {}

        const std::string& GetName() const { return m_Name; }
        void SetName(const std::string& name) { m_Name = name; }

        float GetDuration() const { return m_Duration; }
        void SetDuration(float duration) { m_Duration = duration; }

        float GetTicksPerSecond() const { return m_TicksPerSecond; }
        void SetTicksPerSecond(float tps) { m_TicksPerSecond = tps; }

        KITE_API void AddChannel(const AnimationChannel& channel);
        KITE_API const AnimationChannel* FindChannel(const std::string& boneName) const;
        KITE_API const AnimationChannel* FindChannel(int boneIndex) const;

        const std::vector<AnimationChannel>& GetChannels() const { return m_Channels; }
        std::vector<AnimationChannel>& GetChannels() { return m_Channels; }
        KITE_API size_t GetChannelCount() const;

        KITE_API void AttachQuantizedBacking(std::shared_ptr<const QuantizedAnimationClip> quantized);
        bool HasQuantizedBacking() const noexcept { return m_QuantizedBacking != nullptr; }
        const std::shared_ptr<const QuantizedAnimationClip>& GetQuantizedBacking() const noexcept { return m_QuantizedBacking; }
        KITE_API uint64_t GetMemoryUsageBytes() const noexcept;
        KITE_API BoneTransform EvaluateChannelTransform(size_t channelIndex, float time, const BoneTransform& bind) const;

        const std::vector<AnimationEventDefinition>& GetEvents() const { return m_Events; }
        void SetEvents(std::vector<AnimationEventDefinition> events) { m_Events = std::move(events); }

        const std::vector<SyncMarkerDefinition>& GetSyncMarkers() const { return m_SyncMarkers; }
        void SetSyncMarkers(std::vector<SyncMarkerDefinition> markers) { m_SyncMarkers = std::move(markers); }

        const std::vector<MotionWarpWindowDefinition>& GetMotionWarpWindows() const { return m_MotionWarpWindows; }
        void SetMotionWarpWindows(std::vector<MotionWarpWindowDefinition> windows) { m_MotionWarpWindows = std::move(windows); }

        const std::vector<PoseSearchWindowDefinition>& GetPoseSearchWindows() const { return m_PoseSearchWindows; }
        void SetPoseSearchWindows(std::vector<PoseSearchWindowDefinition> windows) { m_PoseSearchWindows = std::move(windows); }

        const RootMotionConfig& GetRootMotion() const { return m_RootMotion; }
        void SetRootMotion(RootMotionConfig config) { m_RootMotion = std::move(config); }

        const std::vector<AnimationFloatCurve>& GetCurves() const { return m_Curves; }
        void SetCurves(std::vector<AnimationFloatCurve> curves) { m_Curves = std::move(curves); }
        KITE_API const AnimationFloatCurve* FindCurve(const std::string& name) const;

        KITE_API bool Validate(const Skeleton* skeleton = nullptr, std::vector<std::string>* errors = nullptr) const;
        KITE_API bool RebuildDerivedData(const Skeleton* skeleton = nullptr, std::vector<std::string>* errors = nullptr);
        KITE_API bool ReplaceChannels(std::vector<AnimationChannel> channels, const Skeleton* skeleton = nullptr,
                             std::vector<std::string>* errors = nullptr);

        // Wrap or clamp time to clip duration
        KITE_API float WrapTime(float time, bool loop = true) const;

        // Build fast direct boneIndex -> channelIndex lookup table for a target skeleton.
        KITE_API void BuildBoneChannelMap(const Skeleton& skeleton, std::vector<int>& outBoneToChannel) const;

        // Sample local bone poses using pre-validated rig binding (zero steady-state heap allocation).
        KITE_API bool SamplePosePrebound(float time, const Skeleton& skeleton,
                                const std::vector<int>& boneToChannel,
                                const std::vector<BoneTransform>& bindPose,
                                AnimationPose& outPose, bool loop = true,
                                ChannelKeyCursor* cursors = nullptr) const;
        KITE_API bool SamplePosePreboundMasked(float time, const Skeleton& skeleton,
                                      const std::vector<int>& boneToChannel,
                                      const std::vector<BoneTransform>& bindPose,
                                      const BoneLODPlan& lodPlan,
                                      AnimationPose& outPose, bool loop = true,
                                      ChannelKeyCursor* cursors = nullptr) const;
        KITE_API void SampleCurves(float time, bool loop,
                          std::span<const int32_t> curveToProgramCurve,
                          CurveKeyCursor* cursors,
                          float* outProgramCurveValues,
                          size_t programCurveCount) const;

        // Sample local bone poses at time t for a given skeleton (into raw matrices or AnimationPose)
        KITE_API bool SamplePose(float time, const Skeleton& skeleton, std::vector<glm::mat4>& outLocalTransforms, bool loop = true) const;
        KITE_API bool SamplePose(float time, const Skeleton& skeleton, AnimationPose& outPose, bool loop = true) const;

        // Hierarchical forward kinematics solving global transforms: Global[i] = Global[parent] * Local[i]
        KITE_API static bool ComputeGlobalPose(const Skeleton& skeleton, const std::vector<glm::mat4>& localTransforms, std::vector<glm::mat4>& outGlobalMatrices);

        // Compute final GPU skinning palette matrices: Skinning[i] = Global[i] * InverseBindMatrix[i]
        KITE_API static bool ComputeSkinningMatrices(const Skeleton& skeleton, const std::vector<glm::mat4>& globalMatrices, std::vector<glm::mat4>& outSkinningMatrices);

    private:
        std::string m_Name;
        float m_Duration = 0.0f;
        float m_TicksPerSecond = 30.0f;
        std::vector<AnimationChannel> m_Channels;
        std::vector<AnimationEventDefinition> m_Events;
        std::vector<SyncMarkerDefinition> m_SyncMarkers;
        std::vector<MotionWarpWindowDefinition> m_MotionWarpWindows;
        std::vector<PoseSearchWindowDefinition> m_PoseSearchWindows;
        RootMotionConfig m_RootMotion;
        std::vector<AnimationFloatCurve> m_Curves;
        std::unordered_map<std::string, size_t> m_BoneChannelMap;
        std::shared_ptr<const QuantizedAnimationClip> m_QuantizedBacking;
    };

}
