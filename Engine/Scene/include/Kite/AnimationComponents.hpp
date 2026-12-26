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

#include <Kite/UUID.hpp>
#include <Kite/RayTracingData.hpp>
#include <Kite/SkeletalMesh.hpp>
#include <Kite/Animator.hpp>
#include <Kite/RigGraph.hpp>
#include <Kite/AnimationIK.hpp>
#include <Kite/LocomotionWarping.hpp>
#include <Kite/MotionMatchReplication.hpp>
#include <Kite/PoseSearchInteraction.hpp>
#include <Kite/SpringBoneSolver.hpp>
#include <Kite/CharacterController.hpp>
#include <Kite/PhysicsScene.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace Kite {

    struct SkeletalMeshComponent {
        std::shared_ptr<const SkeletalMesh> Mesh = nullptr;
        std::string AssetPath;
        std::string SkeletonPath;
        std::unordered_map<std::string, std::string> MaterialOverrides; // SlotID -> MaterialRef
        std::string BindingDiagnostic; // Transient; never serialized.

        // Visual pattern & material properties matching MeshInstance3D
        int PatternMode = 3; // 3: Solid Color (default for characters)
        float TileScale = 1.0f;
        glm::vec4 Color1{ 0.20f, 0.45f, 0.85f, 1.0f }; // Primary color
        glm::vec4 Color2{ 0.15f, 0.20f, 0.30f, 1.0f }; // Accent color
        bool CastShadows = true;
        bool CastRTShadows = true;
        bool VisibleInRTReflections = true;
        bool RenderCustomDepth = false;
        uint32_t CustomDepthStencilValue = 0u;
        RTParticipationMode RTParticipation = RTParticipationMode::Default;
        bool Visible = true;
        bool ReceiveDecals = true;
        uint32_t DecalReceiverMask = 0xFFFFFFFFu;
        uint32_t LightChannelMask = 0xFFFFFFFFu;
        int32_t ForcedLOD = -1; // -1 follows AnimatorComponent::CurrentLOD; >= 0 forces explicit LOD index
        bool EnableNaniteDeformation = false; // M29 opt-in: compute-deformed VisBuffer + VSM clustering
        SkinningMode Skinning = SkinningMode::LBS;
        bool OverrideMeshSkinningMode = false;
        float HybridDQSBlendFactor = 0.5f;
        std::unordered_map<std::string, float> MorphWeightOverrides; // TargetName -> Weight
        bool EnableCurveDrivenMorphs = true;

        void SetMorphWeight(const std::string& targetName, float weight) {
            if (!targetName.empty() && std::isfinite(weight)) {
                MorphWeightOverrides[targetName] = weight;
            }
        }

        bool ClearMorphWeight(const std::string& targetName) {
            return MorphWeightOverrides.erase(targetName) > 0;
        }

        void ClearAllMorphWeights() {
            MorphWeightOverrides.clear();
        }

        SkeletalMeshComponent() = default;
        explicit SkeletalMeshComponent(const std::shared_ptr<const SkeletalMesh>& mesh, const std::string& assetPath = "", const std::string& skeletonPath = "")
            : Mesh(mesh), AssetPath(assetPath), SkeletonPath(skeletonPath) {}

        bool ReplaceMesh(const std::shared_ptr<const SkeletalMesh>& newMesh, std::string* diagnostic = nullptr) {
            if (!newMesh) {
                if (diagnostic) *diagnostic = "Cannot replace with null or invalid skeletal mesh";
                return false;
            }
            if (!newMesh->Validate(diagnostic)) {
                if (diagnostic && diagnostic->empty()) *diagnostic = "Skeletal mesh validation failed";
                return false;
            }
            Mesh = newMesh;
            BindingDiagnostic.clear();
            return true;
        }
    };

    struct AnimatorComponent {
        std::shared_ptr<Animator> AnimatorInstance = nullptr;

        // Authored asset references and configuration
        std::string BindingDiagnostic; // Transient resource/clone failure; not authored data.
        std::string ControllerPath;
        bool IsUnique = false;

        // Animation playback state
        bool Playing = true;
        float PlaybackSpeed = 1.0f;
        bool ApplyRootMotion = false;
        bool AllowSceneEventDispatch = true;
        bool RequiresPrePhysicsPose = false;
        uint64_t LastTickIndex = 0;

        // Transient fixed-tick double buffer for presentation interpolation (never serialized)
        AnimationPose PrevTickPose;
        AnimationPose CurrTickPose;
        std::vector<float> PrevTickCurves;
        std::vector<float> CurrTickCurves;
        glm::mat4 PrevTickWorldTransform{ 1.0f };
        glm::mat4 CurrTickWorldTransform{ 1.0f };
        uint64_t PrevTickIndex = 0;
        uint64_t CurrTickIndex = 0;
        uint32_t ContinuityEpoch = 1;
        uint32_t PoseGeneration = 0;
        bool HasPresentationHistory = false;
        uint8_t CurrentLOD = 0;
        uint32_t ActiveBoneCount = 0;
        std::vector<std::string> RequiredBoneNames;
        BoneLODPlan ActiveLODPlan;
        uint64_t CachedLODInputHash = 0;
        uint32_t PresentationPoseIntervalTicks = 0;
        bool UseCameraPresentationLOD = false;
        uint32_t ResolvedActiveBoneCount = 0;
        uint32_t ResolvedPoseIntervalTicks = 1;
        float LastProjectedScreenFraction = 1.0f;
        uint64_t LastPoseEvalTick = 0;
        uint32_t ExecutedPoseEvalCount = 0;
        uint32_t SkippedPoseEvalCount = 0;
        uint64_t PrevLODLayoutHash = 0;
        uint64_t CurrLODLayoutHash = 0;
        bool PrePhysicsPoseEvaluated = false;
        uint64_t PrePhysicsTickIndex = 0;

        // Common state machine parameters (cached buffer for ECS serialization and live scripting)
        float Speed = 0.0f;
        bool IsGrounded = true;
        float VerticalVelocity = 0.0f;

        // Typed initial parameter overrides
        std::unordered_map<std::string, float> FloatOverrides;
        std::unordered_map<std::string, int32_t> IntOverrides;
        std::unordered_map<std::string, bool> BoolOverrides;

        // M57 Control Rig 2.0 runtime control state (synced to RigControlOverrides once per tick before parallel PoseVM eval).
        RigControlStateBuffer RigControlOverrides;
        std::unordered_map<std::string, BoneTransform> PendingRigControlTransforms;
        std::unordered_map<std::string, float> PendingRigControlScalars;
        std::unordered_map<std::string, bool> PendingRigControlBools;
        std::vector<std::string> PendingRigControlResets;
        bool PendingRigControlResetAll = false;
        bool RigControlStateDirty = false;

        AnimatorComponent() = default;
        explicit AnimatorComponent(const std::shared_ptr<Animator>& animator)
            : AnimatorInstance(animator) {}

        AnimatorComponent(const AnimatorComponent& other)
            : ControllerPath(other.ControllerPath),
              IsUnique(other.IsUnique),
              Playing(other.Playing),
              PlaybackSpeed(other.PlaybackSpeed),
              ApplyRootMotion(other.ApplyRootMotion),
              AllowSceneEventDispatch(other.AllowSceneEventDispatch),
              RequiresPrePhysicsPose(other.RequiresPrePhysicsPose),
              LastTickIndex(0),
              CurrentLOD(other.CurrentLOD),
              ActiveBoneCount(other.ActiveBoneCount),
              RequiredBoneNames(other.RequiredBoneNames),
              PresentationPoseIntervalTicks(other.PresentationPoseIntervalTicks),
              UseCameraPresentationLOD(other.UseCameraPresentationLOD),
              Speed(other.Speed),
              IsGrounded(other.IsGrounded),
              VerticalVelocity(other.VerticalVelocity),
              FloatOverrides(other.FloatOverrides),
              IntOverrides(other.IntOverrides),
              BoolOverrides(other.BoolOverrides) {
            if (other.AnimatorInstance) {
                AnimatorInstance = other.AnimatorInstance->Clone(&BindingDiagnostic);
            }
        }

        AnimatorComponent& operator=(const AnimatorComponent& other) {
            if (this != &other) {
                ControllerPath = other.ControllerPath;
                IsUnique = other.IsUnique;
                Playing = other.Playing;
                PlaybackSpeed = other.PlaybackSpeed;
                ApplyRootMotion = other.ApplyRootMotion;
                AllowSceneEventDispatch = other.AllowSceneEventDispatch;
                RequiresPrePhysicsPose = other.RequiresPrePhysicsPose;
                LastTickIndex = 0;
                PrevTickPose = AnimationPose{};
                CurrTickPose = AnimationPose{};
                PrevTickCurves.clear();
                CurrTickCurves.clear();
                PrevTickWorldTransform = glm::mat4(1.0f);
                CurrTickWorldTransform = glm::mat4(1.0f);
                PrevTickIndex = 0;
                CurrTickIndex = 0;
                ContinuityEpoch = 1;
                PoseGeneration = 0;
                HasPresentationHistory = false;
                CurrentLOD = other.CurrentLOD;
                ActiveBoneCount = other.ActiveBoneCount;
                RequiredBoneNames = other.RequiredBoneNames;
                ActiveLODPlan = BoneLODPlan{};
                CachedLODInputHash = 0;
                PresentationPoseIntervalTicks = other.PresentationPoseIntervalTicks;
                UseCameraPresentationLOD = other.UseCameraPresentationLOD;
                ResolvedActiveBoneCount = 0;
                ResolvedPoseIntervalTicks = 1;
                LastProjectedScreenFraction = 1.0f;
                LastPoseEvalTick = 0;
                ExecutedPoseEvalCount = 0;
                SkippedPoseEvalCount = 0;
                PrevLODLayoutHash = 0;
                CurrLODLayoutHash = 0;
                PrePhysicsPoseEvaluated = false;
                PrePhysicsTickIndex = 0;
                Speed = other.Speed;
                IsGrounded = other.IsGrounded;
                VerticalVelocity = other.VerticalVelocity;
                FloatOverrides = other.FloatOverrides;
                IntOverrides = other.IntOverrides;
                BoolOverrides = other.BoolOverrides;
                BindingDiagnostic.clear();
                AnimatorInstance = other.AnimatorInstance ? other.AnimatorInstance->Clone(&BindingDiagnostic) : nullptr;
            }
            return *this;
        }

        AnimatorComponent(AnimatorComponent&&) noexcept = default;
        AnimatorComponent& operator=(AnimatorComponent&&) noexcept = default;

        void SetFloat(const std::string& name, float value) {
            const auto* parameter = AnimatorInstance ? AnimatorInstance->GetParameterDeclaration(name) : nullptr;
            if (!std::isfinite(value) || (parameter && parameter->Type != AnimatorParameterType::Float)) return;
            const auto& displayName = parameter ? parameter->Name : name;
            if (displayName == "Speed") Speed = value;
            if (displayName == "VerticalVelocity") VerticalVelocity = value;
            if (parameter) FloatOverrides.erase(parameter->Name);
            FloatOverrides[parameter ? parameter->Id : name] = value;
            if (AnimatorInstance) AnimatorInstance->SetFloat(name, value);
        }

        float GetFloat(const std::string& name, float defaultVal = 0.0f) const {
            if (AnimatorInstance) return AnimatorInstance->GetFloat(name, defaultVal);
            const auto it = FloatOverrides.find(name);
            if (it != FloatOverrides.end()) return it->second;
            if (name == "Speed") return Speed;
            if (name == "VerticalVelocity") return VerticalVelocity;
            return defaultVal;
        }

        void SetInt(const std::string& name, int32_t value) {
            const auto* parameter = AnimatorInstance ? AnimatorInstance->GetParameterDeclaration(name) : nullptr;
            if (parameter && parameter->Type != AnimatorParameterType::Int) return;
            if (parameter) IntOverrides.erase(parameter->Name);
            IntOverrides[parameter ? parameter->Id : name] = value;
            if (AnimatorInstance) AnimatorInstance->SetInt(name, value);
        }

        int32_t GetInt(const std::string& name, int32_t defaultVal = 0) const {
            if (AnimatorInstance) return AnimatorInstance->GetInt(name, defaultVal);
            const auto it = IntOverrides.find(name);
            return it != IntOverrides.end() ? it->second : defaultVal;
        }

        void SetBool(const std::string& name, bool value) {
            const auto* parameter = AnimatorInstance ? AnimatorInstance->GetParameterDeclaration(name) : nullptr;
            if (parameter && parameter->Type != AnimatorParameterType::Bool) return;
            if ((parameter ? parameter->Name : name) == "IsGrounded") IsGrounded = value;
            if (parameter) BoolOverrides.erase(parameter->Name);
            BoolOverrides[parameter ? parameter->Id : name] = value;
            if (AnimatorInstance) AnimatorInstance->SetBool(name, value);
        }

        bool GetBool(const std::string& name, bool defaultVal = false) const {
            if (AnimatorInstance) return AnimatorInstance->GetBool(name, defaultVal);
            const auto it = BoolOverrides.find(name);
            if (it != BoolOverrides.end()) return it->second;
            if (name == "IsGrounded") return IsGrounded;
            return defaultVal;
        }

        void SetTrigger(const std::string& name) {
            if (AnimatorInstance) {
                AnimatorInstance->SetTrigger(name);
            }
        }

        bool PeekTrigger(const std::string& name) const {
            return AnimatorInstance ? AnimatorInstance->PeekTrigger(name) : false;
        }

        bool CheckAndConsumeTrigger(const std::string& name) {
            return AnimatorInstance ? AnimatorInstance->CheckAndConsumeTrigger(name) : false;
        }

        void Update(float dt) {
            if (Playing && AnimatorInstance) {
                AnimatorInstance->Update(dt * PlaybackSpeed);
            }
        }

        ActionCommandResult PlayAction(const std::string& nameOrId) {
            if (!AnimatorInstance) {
                ActionCommandResult res;
                res.Status = ActionCommandStatus::RejectedInvalidState;
                res.Diagnostic = "AnimatorInstance is null";
                return res;
            }
            return AnimatorInstance->TriggerAction(nameOrId);
        }

        ActionCommandResult CancelAction(uint64_t handle) {
            if (!AnimatorInstance) {
                ActionCommandResult res;
                res.Status = ActionCommandStatus::RejectedInvalidState;
                res.Diagnostic = "AnimatorInstance is null";
                return res;
            }
            return AnimatorInstance->CancelAction(handle);
        }

        bool IsActionActive(uint64_t handle = 0) const {
            return AnimatorInstance ? AnimatorInstance->IsActionActive(handle) : false;
        }

        float GetCurveValue(const std::string& name, float defaultVal = 0.0f) const {
            return AnimatorInstance ? AnimatorInstance->GetCurveValue(name, defaultVal) : defaultVal;
        }

        void NotifyContinuityCut() {
            NotifyTeleportDiscontinuity();
        }

        void NotifyTeleportDiscontinuity() {
            ++ContinuityEpoch;
            PrevTickPose = CurrTickPose;
            PrevTickCurves = CurrTickCurves;
            PrevTickWorldTransform = CurrTickWorldTransform;
            PrevTickIndex = CurrTickIndex;
            PrevLODLayoutHash = CurrLODLayoutHash;
            LastPoseEvalTick = 0;
            HasPresentationHistory = false;
            PrePhysicsPoseEvaluated = false;
        }
    };

    struct PendingRootMotionRequest {
        bool Valid = false;
        glm::vec3 LocalTranslation{ 0.0f };
        float YawDeltaRadians = 0.0f;
        float PredictedRemainingYawRadians = 0.0f;
        float SourceDt = 0.0f;
        uint64_t SourceTick = 0;
        uint32_t AnimatorGeneration = 0;
    };

    struct CharacterControllerComponent {
        // Controller Configuration & Physics Settings
        CharacterControllerSettings Settings;

        // Runtime Jolt CharacterController instance
        std::shared_ptr<CharacterController> RuntimeController = nullptr;

        // Pure ECS Input Buffer (Target movement intent populated by player input or AI scripts)
        glm::vec3 MoveDirection{ 0.0f };      // Desired movement direction in horizontal plane (X, Z), normalized
        float WalkSpeed = 3.5f;               // Walking target speed (m/s)
        float RunSpeed = 7.0f;                // Sprinting / Running target speed (m/s)
        bool IsRunning = false;               // Sprint / Run toggle
        float DesiredSpeedOverride = -1.0f;   // Transient horizontal speed override (< 0 uses Walk/RunSpeed)
        bool BypassLocomotionRamp = false;    // Transient ramp bypass (avoids double damping with DetourCrowd)
        bool JumpRequested = false;           // Trigger jump impulse
        float JumpSpeed = 6.0f;               // Vertical jump impulse speed (m/s)
        float TurnSmoothing = 12.0f;          // Smooth yaw rotation rate (s^-1)
        bool OrientRotationToMovement = true; // Automatically align yaw towards MoveDirection
        bool ConsumeRootMotion = true;        // Opt-in consumption of 1-tick deferred Animator RootMotionDelta
        bool EnableRootMotionSteering = false;
        float RootMotionMaxSteerDegPerSec = 180.0f;
        float RootMotionSteerWeight = 0.65f;
        float RootMotionMinSpeedForSteer = 0.1f;
        bool UsePredictiveRootMotionSteering = true;
        float RootMotionYawLookAheadSeconds = 0.35f;
        PendingRootMotionRequest PendingRootMotion;
        PendingRootMotionRequest LastConsumedRootMotion;
        std::string RootMotionDiagnostic;

        // Live Telemetry (Synchronized per physics/render step)
        bool IsGrounded = true;
        CharacterGroundState GroundState = CharacterGroundState::OnGround;
        float CurrentSpeed = 0.0f;            // Horizontal ground speed (m/s)
        glm::vec3 Velocity{ 0.0f };           // Full 3D velocity
        float VerticalVelocity = 0.0f;        // Y velocity
        glm::vec3 GroundNormal{ 0.0f, 1.0f, 0.0f };

        CharacterControllerComponent() = default;

        void PurgePendingRootMotion() {
            PendingRootMotion = {};
            LastConsumedRootMotion = {};
        }

        void InitRuntime(PhysicsScene& scene, const glm::vec3& position, const glm::quat& rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f)) {
            PurgePendingRootMotion();
            RootMotionDiagnostic.clear();
            DesiredSpeedOverride = -1.0f;
            BypassLocomotionRamp = false;
            RuntimeController = std::make_shared<CharacterController>(scene, position, rotation, Settings);
            GroundState = RuntimeController->GetGroundState();
            IsGrounded = RuntimeController->IsOnGround();
            VerticalVelocity = 0.0f;
            Velocity = glm::vec3(0.0f);
            CurrentSpeed = 0.0f;
        }

        void StopRuntime() {
            RuntimeController.reset();
            PurgePendingRootMotion();
            RootMotionDiagnostic.clear();
            DesiredSpeedOverride = -1.0f;
            BypassLocomotionRamp = false;
        }

        void Update(float dt, const glm::vec3* overrideHorizontalVelocity = nullptr) {
            if (!RuntimeController) return;

            // 1. Calculate target horizontal velocity
            glm::vec3 targetVel(0.0f);
            if (overrideHorizontalVelocity) {
                targetVel = *overrideHorizontalVelocity;
            } else {
                const float targetSpeed = (DesiredSpeedOverride >= 0.0f)
                    ? DesiredSpeedOverride
                    : (IsRunning ? RunSpeed : WalkSpeed);
                targetVel = MoveDirection * targetSpeed;
            }
            targetVel.y = 0.0f;

            RuntimeController->SetTargetVelocity(targetVel);

            // 2. Handle jump impulse
            if (JumpRequested) {
                RuntimeController->Jump(JumpSpeed);
                JumpRequested = false;
            }

            // 3. Step physics simulation (root motion or NavCrowd velocity overrides bypass locomotion ramp)
            RuntimeController->Update(dt, (overrideHorizontalVelocity != nullptr) || BypassLocomotionRamp);

            // 4. Update telemetry buffer
            GroundState = RuntimeController->GetGroundState();
            IsGrounded = RuntimeController->IsOnGround();
            Velocity = RuntimeController->GetLinearVelocity();
            VerticalVelocity = Velocity.y;
            GroundNormal = RuntimeController->GetGroundNormal();

            glm::vec3 horizVel(Velocity.x, 0.0f, Velocity.z);
            CurrentSpeed = glm::length(horizVel);
        }
    };

    struct BoneSocketComponent {
        bool Enabled = true;
        std::string SocketId;
        std::string SocketName = "Socket";
        UUID TargetEntityUUID = 0; // 0 = resolve via parent entity with SkeletalMeshComponent/AnimatorComponent
        uint64_t TargetSceneInstanceId = 0; // Transient cross-scene guard (0 = infer owner scene)
        std::string BoneName;
        glm::vec3 LocalPosition{ 0.0f };
        glm::quat LocalRotation{ 1.0f, 0.0f, 0.0f, 0.0f };
        glm::vec3 LocalScale{ 1.0f };
        glm::vec3 AttachmentOffsetPosition{ 0.0f };
        glm::quat AttachmentOffsetRotation{ 1.0f, 0.0f, 0.0f, 0.0f };
        glm::vec3 AttachmentOffsetScale{ 1.0f };
        bool InheritScale = true;
        glm::mat4 LastValidWorldTransform{ 1.0f };
        bool HasValidWorldTransform = false;
        std::string BindingDiagnostic;

        // Transient runtime lookup cache (never serialized or reflected).
        int CachedBoneIndex = -1;
        uint64_t CachedRigStructureHash = 0;
        std::uintptr_t CachedSkeletonPtr = 0;
        uint64_t CachedTargetEntityKey = 0;
        std::string CachedBoneName;
        bool HasCachedBindPose = false;
        glm::mat4 CachedBindPoseObjectFromJoint{ 1.0f };

        void InvalidateBoneCache() noexcept {
            CachedBoneIndex = -1;
            CachedRigStructureHash = 0;
            CachedSkeletonPtr = 0;
            CachedTargetEntityKey = 0;
            CachedBoneName.clear();
            HasCachedBindPose = false;
            CachedBindPoseObjectFromJoint = glm::mat4(1.0f);
        }

        glm::mat4 GetJointFromSocket() const {
            const float rotLenSq = glm::dot(LocalRotation, LocalRotation);
            const glm::quat q = rotLenSq > 1e-8f ? glm::normalize(LocalRotation) : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
            return glm::translate(glm::mat4(1.0f), LocalPosition)
                * glm::mat4_cast(q)
                * glm::scale(glm::mat4(1.0f), LocalScale);
        }

        glm::mat4 GetSocketFromAttachment() const {
            const float rotLenSq = glm::dot(AttachmentOffsetRotation, AttachmentOffsetRotation);
            const glm::quat q = rotLenSq > 1e-8f ? glm::normalize(AttachmentOffsetRotation) : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
            return glm::translate(glm::mat4(1.0f), AttachmentOffsetPosition)
                * glm::mat4_cast(q)
                * glm::scale(glm::mat4(1.0f), AttachmentOffsetScale);
        }
    };

    struct FootIKComponent {
        bool Enabled = true;
        FootIKConfig Config;
        std::vector<BodyID> AdditionalIgnoredBodies;
        FootIKRuntimeState RuntimeState;
        std::string Diagnostic;
    };

    struct LookAtIKComponent {
        bool Enabled = true;
        LookAtIKConfig Config;
        glm::dvec3 TargetWorldPositionD{ 0.0 };
        UUID TargetEntityUUID = 0; // If non-zero, tracks live entity TransformComponent::GetWorldTranslationD()
        bool TargetActive = false;
        LookAtIKRuntimeState RuntimeState;
        std::string Diagnostic;
    };

    struct HandIKComponent {
        bool Enabled = true;
        std::vector<HandIKChainConfig> Chains;
        std::vector<glm::dvec3> TargetWorldPositionsD;
        std::vector<glm::quat> TargetWorldRotations;
        std::vector<UUID> TargetEntityUUIDs;
        std::vector<uint8_t> TargetActives;
        std::vector<uint8_t> HasPoleWorldPositions;
        std::vector<glm::dvec3> PoleWorldPositionsD;
        std::vector<UUID> PoleEntityUUIDs;
        HandIKRuntimeState RuntimeState;
        std::string Diagnostic;
    };

    struct ChainIKComponent {
        bool Enabled = true;
        std::vector<ChainIKConfig> Chains;
        std::vector<glm::dvec3> TargetWorldPositionsD;
        std::vector<UUID> TargetEntityUUIDs;
        std::vector<uint8_t> TargetActives;
        std::vector<uint8_t> HasPoleWorldPositions;
        std::vector<glm::dvec3> PoleWorldPositionsD;
        std::vector<UUID> PoleEntityUUIDs;
        ChainIKRuntimeState RuntimeState;
        std::string Diagnostic;
    };

    struct SpringBoneComponent {
        bool Enabled = true;
        SpringBoneConfig Config;
        SpringBoneRuntimeState RuntimeState;
        std::string Diagnostic;
    };

    struct LocomotionWarpingComponent {
        bool Enabled = true;
        LocomotionWarpingConfig Config;
        OffsetRootBoneConfig OffsetRootConfig;
        bool UseExplicitVelocityOverride = false;
        glm::vec3 ExplicitGroundVelocityWorld{ 0.0f };
        LocomotionWarpingRuntimeState RuntimeState;
        OffsetRootBoneRuntimeState OffsetRootState;
        std::string Diagnostic;
        std::string OffsetRootDiagnostic;
    };

    struct MotionWarpTargetEntry {
        std::string Name;
        glm::dvec3 TargetWorldPositionD{ 0.0, 0.0, 0.0 };
        glm::quat TargetWorldRotation{ 1.0f, 0.0f, 0.0f, 0.0f };
        UUID PairedTargetEntityUUID = 0;
        std::string PairedTargetBoneName;
        glm::vec3 LocalOffsetFromPaired{ 0.0f };
        float YawOffsetFromPairedRadians = 0.0f;
        bool WarpTranslation = true;
        bool WarpRotation = true;
        bool Active = true;
    };

    struct MotionWarpTargetComponent {
        bool Enabled = true;
        std::vector<MotionWarpTargetEntry> Targets;

        // Transient runtime feedback (not serialized)
        bool LastStepWarped = false;
        std::string LastActiveWindowName;
        RootMotionDelta LastWarpedRootMotionDelta{};
        std::string Diagnostic;

        void SetTarget(const std::string& name,
                       const glm::dvec3& worldPosD,
                       const glm::quat& worldRot = glm::quat(1.0f, 0.0f, 0.0f, 0.0f),
                       bool warpTranslation = true,
                       bool warpRotation = true) {
            for (auto& t : Targets) {
                if (t.Name == name) {
                    t.TargetWorldPositionD = worldPosD;
                    t.TargetWorldRotation = worldRot;
                    t.PairedTargetEntityUUID = 0;
                    t.PairedTargetBoneName.clear();
                    t.LocalOffsetFromPaired = glm::vec3(0.0f);
                    t.YawOffsetFromPairedRadians = 0.0f;
                    t.WarpTranslation = warpTranslation;
                    t.WarpRotation = warpRotation;
                    t.Active = true;
                    return;
                }
            }
            MotionWarpTargetEntry entry;
            entry.Name = name;
            entry.TargetWorldPositionD = worldPosD;
            entry.TargetWorldRotation = worldRot;
            entry.WarpTranslation = warpTranslation;
            entry.WarpRotation = warpRotation;
            entry.Active = true;
            Targets.push_back(std::move(entry));
        }

        void ClearTarget(const std::string& name) {
            std::erase_if(Targets, [&](const MotionWarpTargetEntry& e) { return e.Name == name; });
        }

        /// M64-E1.1: Connects a synchronized multi-character PoseSearchInteractionResult to a paired-bone warp target.
        void ApplyInteractionMotionWarpTarget(const std::string& warpTargetName,
                                              UUID partnerEntityUUID,
                                              const std::string& partnerBoneName,
                                              const PoseSearchInteractionResult& interactionResult,
                                              bool warpTranslation = true,
                                              bool warpRotation = true) {
            if (!interactionResult.Valid) return;
            for (auto& t : Targets) {
                if (t.Name == warpTargetName) {
                    t.PairedTargetEntityUUID = partnerEntityUUID;
                    t.PairedTargetBoneName = partnerBoneName;
                    t.LocalOffsetFromPaired = -interactionResult.SampledActorBRelPos;
                    t.YawOffsetFromPairedRadians = -interactionResult.SampledActorBYawOffsetRad;
                    t.WarpTranslation = warpTranslation;
                    t.WarpRotation = warpRotation;
                    t.Active = true;
                    return;
                }
            }
            MotionWarpTargetEntry entry;
            entry.Name = warpTargetName;
            entry.PairedTargetEntityUUID = partnerEntityUUID;
            entry.PairedTargetBoneName = partnerBoneName;
            entry.LocalOffsetFromPaired = -interactionResult.SampledActorBRelPos;
            entry.YawOffsetFromPairedRadians = -interactionResult.SampledActorBYawOffsetRad;
            entry.WarpTranslation = warpTranslation;
            entry.WarpRotation = warpRotation;
            entry.Active = true;
            Targets.push_back(std::move(entry));
        }
    };

    /// M64-E1.1: Pairs both Initiator and Responder MotionWarpTargetComponents from a synchronized query result.
    inline void ApplyInteractionMotionWarpTargets(MotionWarpTargetComponent& initiatorWarp,
                                                    UUID initiatorEntityUUID,
                                                    MotionWarpTargetComponent& responderWarp,
                                                    UUID responderEntityUUID,
                                                    const std::string& warpTargetName,
                                                    const std::string& partnerBoneName,
                                                    const PoseSearchInteractionResult& interactionResult) {
        if (!interactionResult.Valid) return;
        initiatorWarp.ApplyInteractionMotionWarpTarget(
            warpTargetName, responderEntityUUID, partnerBoneName, interactionResult, true, true);
        PoseSearchInteractionResult inv = interactionResult;
        inv.SampledActorBRelPos = -interactionResult.SampledActorBRelPos;
        inv.SampledActorBYawOffsetRad = -interactionResult.SampledActorBYawOffsetRad;
        responderWarp.ApplyInteractionMotionWarpTarget(
            warpTargetName, initiatorEntityUUID, partnerBoneName, inv, true, true);
    }

    struct AnimationEventBufferComponent {
        struct NotifyStateListener {
            UUID OwnerSlotID{ 0 };
            std::function<void(const AnimationNotifyStateEvent&)> Callback;
        };

        std::vector<AnimationEventOccurrence> Events;
        std::vector<AnimationNotifyStateEvent> NotifyStateEvents;
        std::vector<NotifyStateListener> NotifyStateListeners;
        uint64_t TickIndex = 0;
        bool Overflowed = false;

        void Clear() {
            Events.clear();
            NotifyStateEvents.clear();
            Overflowed = false;
        }
    };

    /// M64-E1.2: Compact 12-byte replicated Motion Matching state component over M63 NetworkIdentityComponent.
    struct MotionMatchReplicationComponent {
        bool Enabled = true;
        uint32_t Word0 = 0u;
        uint32_t Word1 = 0u;
        uint32_t Word2 = 0u;
        uint16_t LocalSequence = 0u;
        float MaxSendRateHz = 10.0f;
        int16_t BlendParamXQ = 0;
        int16_t BlendParamYQ = 0;
        float SendAccumSec = 0.0f;

        void SetBlendSpaceParams(float px, float py) noexcept {
            const float cx = std::isfinite(px) ? std::clamp(px, -32.767f, 32.767f) : 0.0f;
            const float cy = std::isfinite(py) ? std::clamp(py, -32.767f, 32.767f) : 0.0f;
            BlendParamXQ = static_cast<int16_t>(std::lround(cx * 1000.0f));
            BlendParamYQ = static_cast<int16_t>(std::lround(cy * 1000.0f));
        }

        void GetBlendSpaceParams(float& outPx, float& outPy) const noexcept {
            outPx = static_cast<float>(BlendParamXQ) * 0.001f;
            outPy = static_cast<float>(BlendParamYQ) * 0.001f;
        }

        void SetState(const ReplicatedMotionMatchState& state) noexcept {
            const auto w = PackMotionMatchStateToWords(state);
            Word0 = w[0];
            Word1 = w[1];
            Word2 = w[2];
        }

        ReplicatedMotionMatchState GetState() const noexcept {
            return UnpackMotionMatchStateFromWords({ Word0, Word1, Word2 });
        }
    };

    /// M64B-B0.1: Zero-allocation sample entry for MotionTrajectoryComponent history ring buffer.
    struct MotionTrajectorySample {
        glm::vec3 WorldPos{ 0.0f };
        glm::vec2 WorldFacingXZ{ 0.0f, 1.0f };
        float ElapsedTime = 0.0f;
    };

    /// M64B-B0.1: ECS Motion Trajectory generator (Past + Future horizons, zero steady-state allocations).
    struct MotionTrajectoryComponent {
        static constexpr uint32_t kHistoryCapacity = 32u;

        // Reflected configuration fields
        bool Enabled = true;
        bool AutoSubmitToAnimator = true;
        bool StrafeMode = false;
        bool UseRootMotionPrediction = true;
        float SampleIntervalSec = 0.05f;
        float GroundAccel = 14.0f;
        float GroundDecel = 18.0f;
        float GroundFriction = 0.0f;
        bool UseSeparateBrakingFriction = false;
        float BrakingFriction = 0.0f;
        float MaxTurnRateDegPerSec = 190.0f;
        float PivotTurnRateDegPerSec = 220.0f;
        float PastHorizon0 = -0.60f;
        float PastHorizon1 = -0.30f;
        float PastHorizon2 = -0.15f;
        float FutureHorizon0 = 0.20f;
        float FutureHorizon1 = 0.40f;
        float FutureHorizon2 = 0.80f;

        // Script/AI-writable external intent (transient)
        glm::vec3 DesiredVelocity{ 0.0f };
        glm::vec3 DesiredFacing{ 0.0f, 0.0f, 1.0f };
        bool HasExternalIntent = false;
        float TurnTieBreakSign = 1.0f;
        bool IsPivoting = false;

        // Fixed-capacity ring buffer (zero steady-state heap allocations)
        std::array<MotionTrajectorySample, kHistoryCapacity> History{};
        uint32_t HistoryWriteIdx = 0u;
        uint32_t HistoryCount = 0u;
        float SampleAccumSec = 0.0f;
        float ClockSec = 0.0f;
        glm::vec3 LastWorldPos{ 0.0f };
        bool HasLastWorldPos = false;

        // Cached output (character-local XZ frame: +Z = forward, +X = right = (fwd.y, -fwd.x))
        std::array<glm::vec2, 3> PastPosXZ{};
        std::array<glm::vec2, 3> PastFacingXZ{ {
            glm::vec2(0.0f, 1.0f), glm::vec2(0.0f, 1.0f), glm::vec2(0.0f, 1.0f)
        } };
        std::array<glm::vec2, 3> PastVelXZ{};
        std::array<glm::vec2, 3> FuturePosXZ{};
        std::array<glm::vec2, 3> FutureFacingXZ{ {
            glm::vec2(0.0f, 1.0f), glm::vec2(0.0f, 1.0f), glm::vec2(0.0f, 1.0f)
        } };
        std::array<glm::vec2, 3> FutureVelXZ{};
        glm::vec3 CurrentHorizontalVelocity{ 0.0f };
        float CurrentGroundSpeed = 0.0f;
        bool TrajectoryValid = false;

        void Reset() noexcept {
            History.fill(MotionTrajectorySample{});
            HistoryWriteIdx = 0u;
            HistoryCount = 0u;
            SampleAccumSec = 0.0f;
            ClockSec = 0.0f;
            LastWorldPos = glm::vec3(0.0f);
            HasLastWorldPos = false;
            PastPosXZ.fill(glm::vec2(0.0f));
            PastFacingXZ.fill(glm::vec2(0.0f, 1.0f));
            PastVelXZ.fill(glm::vec2(0.0f));
            FuturePosXZ.fill(glm::vec2(0.0f));
            FutureFacingXZ.fill(glm::vec2(0.0f, 1.0f));
            FutureVelXZ.fill(glm::vec2(0.0f));
            CurrentHorizontalVelocity = glm::vec3(0.0f);
            CurrentGroundSpeed = 0.0f;
            TrajectoryValid = false;
        }

        void PopulateQuery(PoseSearchQuery& query) const noexcept {
            if (HistoryCount >= 2u) {
                query.HasPastTrajectory = true;
                query.PastTrajectoryCount = 3u;
                query.PastTrajectoryOffsets[0] = PastHorizon0;
                query.PastTrajectoryOffsets[1] = PastHorizon1;
                query.PastTrajectoryOffsets[2] = PastHorizon2;
                for (size_t i = 0; i < 3u; ++i) {
                    query.PastTrajectoryPosXZ[i] = PastPosXZ[i];
                    query.PastTrajectoryFacingXZ[i] = PastFacingXZ[i];
                    query.PastTrajectoryVelXZ[i] = PastVelXZ[i];
                }
            }
            query.FutureTrajectoryCount = 3u;
            query.FutureTrajectoryOffsets[0] = FutureHorizon0;
            query.FutureTrajectoryOffsets[1] = FutureHorizon1;
            query.FutureTrajectoryOffsets[2] = FutureHorizon2;
            for (size_t i = 0; i < 3u; ++i) {
                query.FutureTrajectoryPosXZ[i] = FuturePosXZ[i];
                query.FutureTrajectoryFacingXZ[i] = FutureFacingXZ[i];
                query.FutureTrajectoryVelXZ[i] = FutureVelXZ[i];
                // Keep legacy 3-slot fallback populated as well.
                query.TrajectoryPosXZ[i] = FuturePosXZ[i];
                query.TrajectoryFacingXZ[i] = FutureFacingXZ[i];
            }
            query.HasTrajectoryVelocity = true;
        }
    };

    KITE_API void EvaluateMotionTrajectoryStep(MotionTrajectoryComponent& traj,
                                               const glm::vec3& worldPos,
                                               const glm::vec2& worldFwdXZ,
                                               const glm::vec3& curHorizVel,
                                               const glm::vec3& desiredHorizVel,
                                               const glm::vec3& desiredFaceDir,
                                               float dt) noexcept;

    /// M64B-D0.2: Dual-actor synchronized interaction Motion Matching component.
    /// When IsInitiator is true, the Scene coordinator queries PoseSearchInteractionDatabase
    /// using relative partner transform/velocity, synchronizes both actors' BlendStacks on a
    /// shared clock, and optionally populates paired M55 MotionWarpTargetComponent targets.
    struct InteractionMotionMatchComponent {
        // Reflected configuration fields
        bool Enabled = true;
        bool IsInitiator = true;
        std::string InteractionDatabasePath;
        UUID PartnerEntityUUID{ 0 };
        float TriggerDistance = 3.0f;
        float TriggerIntervalSeconds = 0.08f;
        float BlendSeconds = 0.15f;
        bool UpdateWarpTargets = true;
        std::string WarpTargetName = "InteractionPartner";
        bool LoopClip = false;
        float ContinuingBias = -0.15f;

        // Transient runtime state (not serialized)
        bool Active = false;
        uint32_t ActivePairIndex = UINT32_MAX;
        float SharedTime = 0.0f;
        float QueryAccumSeconds = 0.0f;
        float LastMatchCost = 0.0f;
        uint32_t SyncCount = 0u;
        std::string CachedDatabasePath;
        std::shared_ptr<const PoseSearchInteractionDatabase> CachedDatabase;
        std::string Diagnostic;

        void Reset() noexcept {
            Active = false;
            ActivePairIndex = UINT32_MAX;
            SharedTime = 0.0f;
            QueryAccumSeconds = 0.0f;
            LastMatchCost = 0.0f;
            SyncCount = 0u;
            CachedDatabasePath.clear();
            CachedDatabase.reset();
            Diagnostic.clear();
        }
    };

} // namespace Kite
