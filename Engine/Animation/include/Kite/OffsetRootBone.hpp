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

#include <Kite/AnimationPose.hpp>
#include <Kite/Export.hpp>
#include <Kite/Skeleton.hpp>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <string>
#include <vector>

namespace Kite {

    enum class OffsetRootBoneMode : uint8_t {
        Release = 0,
        Accumulate = 1
    };

    struct OffsetRootBoneConfig {
        bool Enabled = false;
        OffsetRootBoneMode Mode = OffsetRootBoneMode::Release;
        bool UseSplitModes = false; // When true, TranslationMode and RotationMode operate independently (UE5.4 pattern)
        OffsetRootBoneMode TranslationMode = OffsetRootBoneMode::Release;
        OffsetRootBoneMode RotationMode = OffsetRootBoneMode::Release;
        std::string RootBoneName = "root";
        float MaxTranslationOffset = 0.22f;     // Horizontal XZ clamp in meters (<0 = unlimited)
        float MaxYawOffsetRadians = 0.610865f;  // ~35 deg clamp (<0 = unlimited, UE5.4 Max Rotation Error = -1.0)
        bool ClampToTranslationVelocity = false;// UE5.4: cap translation offset by groundSpeed * TranslationSpeedRatio
        float TranslationSpeedRatio = 0.5f;
        float TranslationReleaseRate = 5.5f;    // Base exponential release rate (1/s)
        float YawReleaseRate = 6.5f;            // Base exponential yaw release rate (1/s)
        float TranslationHalfLife = 0.0f;       // Optional half-life in seconds (>0 overrides TranslationReleaseRate via ln(2)/hl)
        float RotationHalfLife = 0.0f;          // Optional half-life in seconds (>0 overrides YawReleaseRate via ln(2)/hl)
        float SpeedReleaseScale = 1.6f;         // Extra release rate per m/s of actor speed
        float TeleportResetDistance = 2.5f;     // Instant reset above this move distance (m)
    };

    struct OffsetRootBoneInput {
        glm::dvec3 ActorWorldPosD{ 0.0 };
        glm::mat4 ActorWorldMatrix{ 1.0f };
        glm::vec3 GroundVelocityWorld{ 0.0f };
        glm::vec3 RootMotionLocalTranslation{ 0.0f };
        float RootMotionYawRadians = 0.0f;
        bool IsGrounded = true;
    };

    struct OffsetRootBoneRuntimeState {
        glm::vec3 OffsetWorldXZ{ 0.0f };
        float OffsetYawRadians = 0.0f;
        glm::dvec3 PrevActorWorldPosD{ 0.0 };
        float PrevActorWorldYaw = 0.0f;
        bool Initialized = false;
        std::vector<glm::mat4> ScratchGlobals;

        void Reset() noexcept {
            OffsetWorldXZ = glm::vec3(0.0f);
            OffsetYawRadians = 0.0f;
            PrevActorWorldPosD = glm::dvec3(0.0);
            PrevActorWorldYaw = 0.0f;
            Initialized = false;
        }
    };

    /// Pure-CPU OffsetRootBone solver (UE5.4 pattern) that decouples the visual skeleton root
    /// from the physics capsule by absorbing bounded translation/yaw delta and spring-releasing.
    /// Zero dependency on Scene, Physics, or RHI modules.
    class OffsetRootBoneSolver {
    public:
        KITE_API static bool Solve(AnimationPose& ioPose,
                                   const Skeleton& skeleton,
                                   const std::vector<size_t>& evalOrder,
                                   const OffsetRootBoneConfig& config,
                                   const OffsetRootBoneInput& input,
                                   float fixedDt,
                                   OffsetRootBoneRuntimeState& ioState,
                                   std::string* outDiagnostic = nullptr);
    };

} // namespace Kite
