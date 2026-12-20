#pragma once

#include <Kite/AnimationIK.hpp>
#include <Kite/LocomotionWarping.hpp>
#include <Kite/MotionWarping.hpp>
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

        // Control Rig 2.0 (M57 Wave 1)
        RigControlStateBuffer* RigControlState = nullptr;
    };

} // namespace Kite
