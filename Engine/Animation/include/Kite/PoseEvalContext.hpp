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

#include <Kite/AnimationIK.hpp>
#include <Kite/LocomotionWarping.hpp>
#include <Kite/OffsetRootBone.hpp>
#include <Kite/MotionWarping.hpp>
#include <Kite/RigGraph.hpp>
#include <Kite/SpringBoneSolver.hpp>
#include <glm/glm.hpp>
#include <cstdint>
#include <span>
#include <string>

namespace Kite {

    struct RigControlStateBuffer;

    /// Pure-CPU per-evaluation world/component context passed into PoseVM without Scene/Physics/RHI dependencies.
    struct PoseEvalContext {
        float FixedDt = 0.0f;
        double WorldTimeSeconds = 0.0;
        glm::dvec3 ActorWorldPosD{ 0.0 };
        glm::mat4 ActorWorldMatrix{ 1.0f };
        glm::vec3 GroundVelocityWorld{ 0.0f };
        bool IsGrounded = true;

        // Locomotion Warping (Stride, Orientation & Foot Locking)
        const LocomotionWarpingConfig* LocomotionWarpConfig = nullptr;
        LocomotionWarpingRuntimeState* LocomotionWarpState = nullptr;
        std::string* LocomotionWarpDiagnostic = nullptr;

        // OffsetRootBone (decouples visual root from physics capsule)
        const OffsetRootBoneConfig* OffsetRootConfig = nullptr;
        OffsetRootBoneRuntimeState* OffsetRootState = nullptr;
        glm::vec3 RootMotionLocalTranslation{ 0.0f };
        float RootMotionYawRadians = 0.0f;
        bool HasRootMotionOverride = false;
        std::string* OffsetRootDiagnostic = nullptr;

        // Two-Bone Foot IK
        const FootIKConfig* FootIK = nullptr;
        FootIKRuntimeState* FootIKState = nullptr;
        AnimationIKSolver::ContactTraceFn FootContactTraceFn{};
        std::string* FootIKDiagnostic = nullptr;

        // Distributed Look-At / Aim Offset IK
        const LookAtIKConfig* LookAtIK = nullptr;
        LookAtIKRuntimeState* LookAtIKState = nullptr;
        glm::vec3 LookAtTargetLocal{ 0.0f };
        bool LookAtTargetActive = false;
        std::string* LookAtIKDiagnostic = nullptr;

        // Two-Bone Hand / Arm IK
        std::span<const HandIKChainConfig> HandIKChains{};
        std::span<const HandIKTargetInput> HandIKTargets{};
        HandIKRuntimeState* HandIKState = nullptr;
        std::string* HandIKDiagnostic = nullptr;

        // Multi-Bone FABRIK / CCD Chain IK
        std::span<const ChainIKConfig> ChainIKChains{};
        std::span<const ChainIKTargetInput> ChainIKTargets{};
        ChainIKRuntimeState* ChainIKState = nullptr;
        std::string* ChainIKDiagnostic = nullptr;

        // Pure-CPU Spring / Jiggle Bones (+ optional M32 Wind callback)
        const SpringBoneConfig* SpringBone = nullptr;
        SpringBoneRuntimeState* SpringBoneState = nullptr;
        SpringBoneSolver::WindSampleFn WindSampleFn{};
        std::string* SpringBoneDiagnostic = nullptr;

        // Motion Warping (M55 Wave 1)
        std::span<const MotionWarpTarget> MotionWarpTargets{};

        // Control Rig 2.0 (M57 Wave 1) + Scene Interaction
        RigControlStateBuffer* RigControlState = nullptr;
        RigWorldTraceFn RigWorldTrace{};
        RigSceneEntityLookupFn RigSceneEntityLookup{};
    };

} // namespace Kite
