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

#include "GASPControlScript.hpp"

#include <Kite/AnimationComponents.hpp>
#include <Kite/AnimationResources.hpp>
#include <Kite/CameraComponents.hpp>
#include <Kite/ChooserTable.hpp>
#include <Kite/Components.hpp>
#include <Kite/DecalComponents.hpp>
#include <Kite/DecalProjectionHelper.hpp>
#include <Kite/DistanceMatching.hpp>
#include <Kite/PhysicsScene.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneVFXSystem.hpp>
#include <Kite/Input.hpp>
#include <Kite/KeyCodes.hpp>
#include <Kite/Log.hpp>

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace {

    glm::vec2 NormalizeXZ(const glm::vec2& v, const glm::vec2& fallback = glm::vec2(0.0f, 1.0f)) {
        const float lenSq = glm::dot(v, v);
        if (lenSq < 1e-8f) {
            return fallback;
        }
        return v / std::sqrt(lenSq);
    }

    // Arc-based 2D direction turn that avoids the 180-degree linear-mix singularity
    // by breaking antiparallel symmetry consistently along tieBreakSign.
    glm::vec2 RotateDirXZTowards(const glm::vec2& cur,
                                 const glm::vec2& target,
                                 float maxAngleRad,
                                 float tieBreakSign) {
        const glm::vec2 a = NormalizeXZ(cur, glm::vec2(0.0f, -1.0f));
        const glm::vec2 b = NormalizeXZ(target, a);
        const float d = std::clamp(glm::dot(a, b), -1.0f, 1.0f);
        const float angle = std::acos(d);
        if (angle < 1e-4f) {
            return b;
        }
        const float crossY = a.y * b.x - a.x * b.y;
        const float sign = (std::abs(crossY) > 1e-3f)
            ? ((crossY > 0.0f) ? 1.0f : -1.0f)
            : ((tieBreakSign >= 0.0f) ? 1.0f : -1.0f);
        const float stepAng = sign * std::min(angle, std::max(0.0f, maxAngleRad));
        const float c = std::cos(stepAng);
        const float s = std::sin(stepAng);
        return NormalizeXZ(glm::vec2(a.x * c + a.y * s, -a.x * s + a.y * c), b);
    }

    // Must match RotateXZIntoFrame in Engine/Animation/src/PoseSearchDatabase.cpp:
    // frameFwd maps to +Z (0, 1) and right = (frameFwd.y, -frameFwd.x).
    glm::vec2 RotateXZIntoCharFrame(const glm::vec2& worldVecXZ, const glm::vec2& frameFwdXZ) {
        const glm::vec2 right(frameFwdXZ.y, -frameFwdXZ.x);
        return glm::vec2(glm::dot(worldVecXZ, right), glm::dot(worldVecXZ, frameFwdXZ));
    }

    glm::vec3 ClampVecLength(const glm::vec3& v, float maxLen) {
        const float lenSq = glm::dot(v, v);
        if (lenSq > maxLen * maxLen && lenSq > 1e-8f) {
            return v * (maxLen / std::sqrt(lenSq));
        }
        return v;
    }

} // namespace

void GASPControlScript::RegisterFields(Kite::ScriptFieldRegistry& reg) {
    reg.AddField("StrafeMode", &GASPControlScript::StrafeMode, "Lock facing toward camera (toggle: Tab)");
    reg.AddField("WalkSpeed", &GASPControlScript::WalkSpeed, 0.5f, 4.0f, "Walk speed (m/s) while holding Alt");
    reg.AddField("RunSpeed", &GASPControlScript::RunSpeed, 1.5f, 8.0f, "Default run speed (m/s)");
    reg.AddField("SprintSpeed", &GASPControlScript::SprintSpeed, 3.0f, 12.0f, "Sprint speed (m/s) while holding Shift");
    reg.AddField("CrouchSpeed", &GASPControlScript::CrouchSpeed, 0.5f, 4.0f, "Crouch speed (m/s)");
    reg.AddField("TurnSpeed", &GASPControlScript::TurnSpeed, 1.0f, 30.0f, "Character yaw slerp rate (1/s)");
    reg.AddField("MouseSensitivity", &GASPControlScript::MouseSensitivity, 0.02f, 2.0f, "Mouse orbit sensitivity");
    reg.AddField("InvertMouseX", &GASPControlScript::InvertMouseX, "Invert horizontal mouse look");
    reg.AddField("InvertMouseY", &GASPControlScript::InvertMouseY, "Invert vertical mouse look");
    reg.AddField("MeshForwardYawOffsetDeg", &GASPControlScript::MeshForwardYawOffsetDeg, -180.0f, 180.0f, "Extra yaw offset for skeletal rest pose forward axis");
    reg.AddField("EnableRootMotionSteering", &GASPControlScript::EnableRootMotionSteering, "Enable bounded root motion steering (toggle: F2)");
    reg.AddField("RootMotionMaxSteerDegPerSec", &GASPControlScript::RootMotionMaxSteerDegPerSec, 30.0f, 540.0f, "Max root motion steering yaw rate (deg/s)");
    reg.AddField("RootMotionSteerWeight", &GASPControlScript::RootMotionSteerWeight, 0.0f, 1.0f, "Blend weight toward wish direction during root motion steering");
}

void GASPControlScript::OnCreate() {
    m_IsCrouching = false;
    m_IsPivoting = false;
    m_PivotHoldTimer = 0.0f;
    m_PivotCooldown = 0.0f;
    m_PivotTurnSign = 1.0f;
    m_IsStarting = false;
    m_StartHoldTimer = 0.0f;
    m_PrevWishActive = false;
    m_FootIKUserEnabled = true;
    m_MotionMatchConfigured = false;
    m_IsTraversing = false;
    m_TraversalMontageHandle = 0u;
    m_TraversalElapsed = 0.0f;
    m_TraversalDuration = 0.0f;
    m_TraversalStartPos = glm::vec3(0.0f);
    m_TraversalEndPos = glm::vec3(0.0f);
    m_TraversalMontageCache.clear();
    m_WeaponStance = 0;
    m_PistolEntity = Kite::Entity{};
    m_RifleEntity = Kite::Entity{};
    m_PistolOverlayWeight = 0.0f;
    m_RifleOverlayWeight = 0.0f;
    m_FireCooldown = 0.0f;
    m_WeaponMontagesLoaded = false;
    m_MtgPistolFire.reset();
    m_MtgPistolReload.reset();
    m_MtgRifleFire.reset();
    m_MtgRifleReload.reset();
    m_BulletDecalCursor = 0u;
    m_BulletDecalPool.fill(Kite::Entity{});
    m_BulletDecalPoolReady = false;
    m_VfxRngState = 0x9E3779B9u;
    m_PrevFootLockL = 0.0f;
    m_PrevFootLockR = 0.0f;
    m_FootstepCooldownL = 0.0f;
    m_FootstepCooldownR = 0.0f;
    m_PrevGrounded = true;
    m_SpawnGraceTicks = 4;
    m_DesiredFaceDir = glm::vec3(0.0f, 0.0f, -1.0f);
    m_PoseBonesResolved = false;
    m_PelvisBoneIdx = -1;
    m_LeftFootBoneIdx = -1;
    m_RightFootBoneIdx = -1;
    m_HasPoseHistory = false;
    m_LeftFootPos = glm::vec3(0.0f);
    m_RightFootPos = glm::vec3(0.0f);
    m_PelvisPos = glm::vec3(0.0f);
    m_LeftFootVel = glm::vec3(0.0f);
    m_RightFootVel = glm::vec3(0.0f);
    m_PelvisVel = glm::vec3(0.0f);
    m_TelemetryCooldown = 0.0f;

    if (HasComponent<Kite::CharacterControllerComponent>()) {
        auto& ccc = GetComponent<Kite::CharacterControllerComponent>();
        ccc.WalkSpeed = RunSpeed;
        ccc.RunSpeed = SprintSpeed;
        ccc.TurnSmoothing = TurnSpeed;
        ccc.OrientRotationToMovement = false;
        ccc.ConsumeRootMotion = EnableRootMotionSteering;
        ccc.EnableRootMotionSteering = EnableRootMotionSteering;
        ccc.RootMotionMaxSteerDegPerSec = RootMotionMaxSteerDegPerSec;
        ccc.RootMotionSteerWeight = RootMotionSteerWeight;
    }
    if (!HasComponent<Kite::PawnControlInputComponent>()) {
        auto& pawn = GetEntity().AddComponent<Kite::PawnControlInputComponent>();
        pawn.ControlEulerDeg = { -14.0f, 0.0f, 0.0f };
    }
    if (!HasComponent<Kite::MotionTrajectoryComponent>()) {
        auto& traj = GetEntity().AddComponent<Kite::MotionTrajectoryComponent>();
        traj.AutoSubmitToAnimator = false;
        traj.Reset();
    }
    if (HasComponent<Kite::AnimatorComponent>()) {
        auto& anim = GetComponent<Kite::AnimatorComponent>();
        anim.Playing = true;
        anim.PlaybackSpeed = 1.0f;
        anim.ApplyRootMotion = EnableRootMotionSteering;
        anim.SetBool("IsGrounded", true);
        anim.SetBool("IsCrouching", false);
        anim.SetFloat("VerticalVelocity", 0.0f);
        anim.SetFloat("Speed", 0.0f);
        anim.SetInt("Gait", 0);
        anim.SetBool("IsPivoting", false);
        anim.SetBool("IsStarting", false);
        anim.SetBool("IsTraversing", false);
        anim.SetFloat("WeaponOverlayWeight", 0.0f);
        anim.SetFloat("PistolOverlayWeight", 0.0f);
        anim.SetFloat("RifleOverlayWeight", 0.0f);
        anim.SetFloat("LeanLeftWeight", 0.0f);
        anim.SetFloat("LeanRightWeight", 0.0f);
    }
    SyncWeaponVisuals();

    KITE_INFO("GASPControlScript ready: WASD Run, Alt Walk, Shift Sprint, C/Ctrl Crouch, Space Jump/Traversal, 1/2/3 Weapon Overlay, LMB/F Fire, R Reload, Tab Strafe, Click/RMB/Q/E Camera, F1 FootIK, F2 RootMotionSteer, I Telemetry");
}

void GASPControlScript::ResolvePoseBonesIfNeeded() {
    if (m_PoseBonesResolved || !HasComponent<Kite::AnimatorComponent>()) {
        return;
    }
    const auto& anim = GetComponent<Kite::AnimatorComponent>();
    if (!anim.AnimatorInstance) {
        return;
    }
    const auto skel = anim.AnimatorInstance->GetSkeleton();
    if (!skel) {
        return;
    }
    m_PelvisBoneIdx = skel->FindBoneIndex("pelvis");
    m_LeftFootBoneIdx = skel->FindBoneIndex("foot_l");
    m_RightFootBoneIdx = skel->FindBoneIndex("foot_r");
    m_PoseBonesResolved = (m_PelvisBoneIdx >= 0 || m_LeftFootBoneIdx >= 0 || m_RightFootBoneIdx >= 0);
}

void GASPControlScript::UpdatePoseFeatureHistory(float dt) {
    if (dt <= 1e-4f || !HasComponent<Kite::AnimatorComponent>()) {
        return;
    }
    ResolvePoseBonesIfNeeded();
    if (!m_PoseBonesResolved) {
        return;
    }
    const auto& anim = GetComponent<Kite::AnimatorComponent>();
    if (!anim.AnimatorInstance) {
        return;
    }
    const auto& globals = anim.AnimatorInstance->GetGlobalMatrices();
    auto readLocalPos = [&](int idx, const glm::vec3& fallback) -> glm::vec3 {
        if (idx >= 0 && static_cast<size_t>(idx) < globals.size()) {
            const glm::vec3 p = glm::vec3(globals[static_cast<size_t>(idx)][3]);
            if (std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z)) {
                return p;
            }
        }
        return fallback;
    };

    const glm::vec3 curLF = readLocalPos(m_LeftFootBoneIdx, m_LeftFootPos);
    const glm::vec3 curRF = readLocalPos(m_RightFootBoneIdx, m_RightFootPos);
    const glm::vec3 curPel = readLocalPos(m_PelvisBoneIdx, m_PelvisPos);

    // Guard Tick 1 before first Animator evaluation populates m_GlobalMatrices (identity = origin).
    if (!m_HasPoseHistory && glm::length(curPel) < 0.25f) {
        return;
    }

    if (!m_HasPoseHistory) {
        m_LeftFootPos = curLF;
        m_RightFootPos = curRF;
        m_PelvisPos = curPel;
        m_LeftFootVel = glm::vec3(0.0f);
        m_RightFootVel = glm::vec3(0.0f);
        m_PelvisVel = glm::vec3(0.0f);
        m_HasPoseHistory = true;
        return;
    }

    const float smooth = 1.0f - std::exp(-20.0f * dt);
    const glm::vec3 rawLFVel = ClampVecLength((curLF - m_LeftFootPos) / dt, 15.0f);
    const glm::vec3 rawRFVel = ClampVecLength((curRF - m_RightFootPos) / dt, 15.0f);
    const glm::vec3 rawPelVel = ClampVecLength((curPel - m_PelvisPos) / dt, 15.0f);

    m_LeftFootVel = glm::mix(m_LeftFootVel, rawLFVel, smooth);
    m_RightFootVel = glm::mix(m_RightFootVel, rawRFVel, smooth);
    m_PelvisVel = glm::mix(m_PelvisVel, rawPelVel, smooth);
    m_LeftFootPos = curLF;
    m_RightFootPos = curRF;
    m_PelvisPos = curPel;
}

void GASPControlScript::BuildAndSubmitMotionMatchQuery(const glm::vec3& curHorizVel,
                                                       const glm::vec3& desiredHorizVel,
                                                       const glm::vec3& curFaceDir,
                                                       const glm::vec3& desiredFaceDir,
                                                       float groundAccel,
                                                       float groundDecel,
                                                       float groundFriction,
                                                       bool useSeparateBrakingFriction,
                                                       float brakingFriction) {
    Kite::PoseSearchQuery query{};
    const glm::vec2 baseFwdXZ = NormalizeXZ(glm::vec2(curFaceDir.x, curFaceDir.z), glm::vec2(0.0f, -1.0f));
    const glm::vec2 desiredFwdXZ = NormalizeXZ(glm::vec2(desiredFaceDir.x, desiredFaceDir.z), baseFwdXZ);

    // Predict future trajectory at UE5.4 PSS_Default horizons: 0.35s, 0.70s, 1.00s
    constexpr std::array<float, 3> kFutureHorizons = { 0.35f, 0.70f, 1.00f };
    constexpr std::array<float, 3> kLegacyHorizons = { 0.35f, 0.70f, 1.00f };
    constexpr float kSubDt = 0.05f;
    const bool accelerating = glm::length(desiredHorizVel) > 0.1f;
    const float accelRate = std::max(0.5f, groundAccel);
    const float decelRate = std::max(0.5f, groundDecel);
    const float friction = std::max(0.0f, groundFriction);

    const auto moveTowardsXZ = [](const glm::vec2& cur, const glm::vec2& target, float maxDelta) noexcept -> glm::vec2 {
        const glm::vec2 diff = target - cur;
        const float diffLen = glm::length(diff);
        if (diffLen <= maxDelta || diffLen < 1e-5f) {
            return target;
        }
        return cur + (diff / diffLen) * maxDelta;
    };

    auto simulateTrajectory = [&](const std::array<float, 3>& horizons,
                                  std::array<glm::vec2, 3>& outPos,
                                  std::array<glm::vec2, 3>& outFac) {
        glm::vec2 simPosXZ(0.0f);
        glm::vec2 simVelXZ(curHorizVel.x, curHorizVel.z);
        const glm::vec2 targetVelXZ(desiredHorizVel.x, desiredHorizVel.z);
        glm::vec2 simFwdXZ = baseFwdXZ;

        float simT = 0.0f;
        for (size_t h = 0; h < horizons.size(); ++h) {
            while (simT + 1e-4f < horizons[h]) {
                const float step = std::min(kSubDt, horizons[h] - simT);
                const bool hasSimInput = glm::dot(targetVelXZ, targetVelXZ) > 1e-6f;
                if ((friction > 0.0f || useSeparateBrakingFriction) && step > 0.0f) {
                    if (!hasSimInput) {
                        const float stopFric = useSeparateBrakingFriction
                            ? std::max(0.0f, brakingFriction)
                            : friction;
                        if (stopFric > 0.0f) {
                            simVelXZ *= std::exp(-stopFric * step);
                        }
                        simVelXZ = moveTowardsXZ(simVelXZ, glm::vec2(0.0f), decelRate * step);
                    } else {
                        const float curSpd = glm::length(simVelXZ);
                        const bool simReversing = (curSpd > 0.25f) && (glm::dot(simVelXZ, targetVelXZ) < 0.0f);
                        if (simReversing) {
                            if (friction > 0.0f) {
                                simVelXZ *= std::exp(-0.5f * friction * step);
                            }
                            simVelXZ = moveTowardsXZ(simVelXZ, targetVelXZ, std::max(accelRate, decelRate) * step);
                        } else {
                            const float targetSpdSq = glm::dot(targetVelXZ, targetVelXZ);
                            if (friction > 0.0f && curSpd > 0.05f && targetSpdSq > 0.0025f) {
                                const glm::vec2 wishDir = targetVelXZ / std::sqrt(targetSpdSq);
                                simVelXZ = simVelXZ - (simVelXZ - wishDir * curSpd) * std::min(1.0f, friction * step);
                            }
                            simVelXZ = moveTowardsXZ(simVelXZ, targetVelXZ, accelRate * step);
                        }
                    }
                } else {
                    const bool simReversing = accelerating && (glm::dot(simVelXZ, targetVelXZ) < 0.0f);
                    const float maxDelta = ((!accelerating || simReversing) ? std::max(accelRate, decelRate) : accelRate) * step;
                    simVelXZ = moveTowardsXZ(simVelXZ, targetVelXZ, maxDelta);
                }
                const float simSpeed = glm::length(simVelXZ);
                const float targetSpeedLen = glm::length(targetVelXZ);
                glm::vec2 stepTargetFwd = desiredFwdXZ;
                float stepTurnRadPerSec = glm::radians(260.0f);
                if (!StrafeMode && targetSpeedLen > 0.1f) {
                    const glm::vec2 targetDirXZ = targetVelXZ / targetSpeedLen;
                    const float simDot = (simSpeed > 0.25f) ? glm::dot(simVelXZ / simSpeed, targetDirXZ) : 1.0f;
                    if (simDot < -0.35f && simSpeed > 1.80f) {
                        stepTargetFwd = simVelXZ / simSpeed; // Hold facing while braking!
                    } else {
                        stepTargetFwd = targetDirXZ;
                        if (m_IsPivoting) {
                            stepTurnRadPerSec = glm::radians(320.0f);
                        }
                    }
                }
                simPosXZ += simVelXZ * step;
                simFwdXZ = RotateDirXZTowards(simFwdXZ, stepTargetFwd, stepTurnRadPerSec * step, m_PivotTurnSign);
                simT += step;
            }
            outPos[h] = RotateXZIntoCharFrame(simPosXZ, baseFwdXZ);
            outFac[h] = NormalizeXZ(RotateXZIntoCharFrame(simFwdXZ, baseFwdXZ), glm::vec2(0.0f, 1.0f));
        }
    };

    // Populate Past trajectory + bone pose/vel channels from PoseHistory when available.
    bool populatedFromHistory = false;
    if (HasComponent<Kite::AnimatorComponent>()) {
        const auto& anim = GetComponent<Kite::AnimatorComponent>();
        if (anim.AnimatorInstance && anim.AnimatorInstance->GetStateMachine()) {
            const auto& inst = anim.AnimatorInstance->GetStateMachine()->GetInstanceState();
            if (const auto& activeDb = inst.GetActivePoseSearchDatabase()) {
                populatedFromHistory = inst.BuildMotionMatchQueryFromHistory(
                    activeDb->GetSchema(), query);
            }
        }
    }

    // Populate Future (and Past/legacy) trajectory via M64B MotionTrajectoryComponent when present.
    bool populatedTrajectoryFromComponent = false;
    if (HasComponent<Kite::MotionTrajectoryComponent>() && HasComponent<Kite::TransformComponent>()) {
        auto& traj = GetComponent<Kite::MotionTrajectoryComponent>();
        traj.AutoSubmitToAnimator = false;
        traj.StrafeMode = StrafeMode;
        traj.GroundAccel = groundAccel;
        traj.GroundDecel = groundDecel;
        traj.GroundFriction = groundFriction;
        traj.UseSeparateBrakingFriction = useSeparateBrakingFriction;
        traj.BrakingFriction = brakingFriction;
        traj.IsPivoting = m_IsPivoting;
        traj.TurnTieBreakSign = m_PivotTurnSign;
        traj.DesiredVelocity = desiredHorizVel;
        traj.DesiredFacing = desiredFaceDir;
        traj.HasExternalIntent = true;
        Kite::EvaluateMotionTrajectoryStep(
            traj,
            GetComponent<Kite::TransformComponent>().Translation,
            baseFwdXZ,
            curHorizVel,
            desiredHorizVel,
            desiredFaceDir,
            1.0f / 60.0f);
        traj.PopulateQuery(query);
        populatedTrajectoryFromComponent = true;
    }

    if (!populatedTrajectoryFromComponent) {
        std::array<glm::vec2, 3> futurePos{};
        std::array<glm::vec2, 3> futureFac{};
        simulateTrajectory(kFutureHorizons, futurePos, futureFac);
        query.FutureTrajectoryCount = 3u;
        for (size_t h = 0; h < 3u; ++h) {
            query.FutureTrajectoryOffsets[h] = kFutureHorizons[h];
            query.FutureTrajectoryPosXZ[h] = futurePos[h];
            query.FutureTrajectoryFacingXZ[h] = futureFac[h];
        }

        simulateTrajectory(kLegacyHorizons, query.TrajectoryPosXZ, query.TrajectoryFacingXZ);
    }

    // Only write legacy foot/pelvis fields when PoseHistory did not already populate
    // schema-aligned custom samples (avoids overwriting smoothed history features).
    if (!populatedFromHistory) {
        const glm::vec2 worldVelLocalXZ = RotateXZIntoCharFrame(glm::vec2(curHorizVel.x, curHorizVel.z), baseFwdXZ);
        const glm::vec3 worldHorizVelLocal(worldVelLocalXZ.x, 0.0f, worldVelLocalXZ.y);
        query.LeftFootPos = m_LeftFootPos;
        query.RightFootPos = m_RightFootPos;
        query.LeftFootVel = m_LeftFootVel + worldHorizVelLocal;
        query.RightFootVel = m_RightFootVel + worldHorizVelLocal;
        query.PelvisVel = glm::vec3(worldVelLocalXZ.x, m_PelvisVel.y, worldVelLocalXZ.y);
    }
    query.UsePoseFeatures = populatedFromHistory || m_HasPoseHistory;

    SetMotionMatchQuery(query);
}

bool GASPControlScript::TryStartTraversal(const glm::vec3& curFaceDir, float horizSpeed) {
    if (m_IsTraversing || !HasComponent<Kite::TransformComponent>() || !HasComponent<Kite::AnimatorComponent>()) {
        return false;
    }
    const auto& tc = GetComponent<Kite::TransformComponent>();
    const auto& anim = GetComponent<Kite::AnimatorComponent>();
    if (!anim.AnimatorInstance || !anim.AnimatorInstance->GetSkeleton()) {
        return false;
    }
    const glm::vec3 fwd = glm::normalize(glm::vec3(curFaceDir.x, 0.0f, curFaceDir.z));
    if (!std::isfinite(fwd.x) || !std::isfinite(fwd.z)) {
        return false;
    }

    auto* sceneData = GetEntity().GetSceneData();
    Kite::PhysicsScene* physScene = (sceneData && sceneData->GetRuntimeScene())
        ? sceneData->GetRuntimeScene()->GetPhysicsScene()
        : nullptr;
    if (!physScene) {
        return false;
    }

    Kite::BodyID selfBodyID{};
    if (HasComponent<Kite::CharacterControllerComponent>()) {
        const auto& ccc = GetComponent<Kite::CharacterControllerComponent>();
        if (ccc.RuntimeController) {
            selfBodyID = ccc.RuntimeController->GetInnerBodyID();
        }
    }

    Kite::PhysicsQueryFilter filter{};
    filter.TriggerMode = Kite::QueryTriggerMode::Ignore;
    filter.IgnoreBody = selfBodyID;

    Kite::RayCastHit frontHit{};
    bool foundWall = false;
    for (float h : { 0.55f, 0.95f, 1.35f, 1.85f }) {
        const glm::vec3 rayOrigin = tc.Translation + glm::vec3(0.0f, h, 0.0f);
        if (physScene->CastRay(rayOrigin, fwd, 1.80f, frontHit, filter) &&
            frontHit.HitBodyID != selfBodyID && frontHit.Normal.y < 0.5f) {
            foundWall = true;
            break;
        }
    }
    if (!foundWall) {
        return false;
    }

    const glm::vec3 wallInDir = glm::normalize(glm::vec3(-frontHit.Normal.x, 0.0f, -frontHit.Normal.z));
    const glm::vec3 topProbeOrigin = frontHit.Position + wallInDir * 0.15f + glm::vec3(0.0f, 3.0f, 0.0f);
    Kite::RayCastHit topHit{};
    if (!physScene->CastRay(topProbeOrigin, glm::vec3(0.0f, -1.0f, 0.0f), 4.0f, topHit, filter)) {
        return false;
    }
    const float obstacleHeight = topHit.Position.y - tc.Translation.y;
    if (obstacleHeight < 0.40f || obstacleHeight > 2.85f) {
        return false;
    }

    // Measure obstacle depth & detect back-side drop for Hurdle/Vault vs Mantle.
    bool hasBackDrop = false;
    float obstacleDepth = 1.6f;
    glm::vec3 landingPos = topHit.Position + wallInDir * 0.45f;
    for (float d = 0.45f; d <= 1.35f; d += 0.30f) {
        Kite::RayCastHit farHit{};
        const glm::vec3 farOrigin = frontHit.Position + wallInDir * d + glm::vec3(0.0f, obstacleHeight + 1.0f, 0.0f);
        if (!physScene->CastRay(farOrigin, glm::vec3(0.0f, -1.0f, 0.0f), obstacleHeight + 2.5f, farHit, filter) ||
            (topHit.Position.y - farHit.Position.y) > 0.45f) {
            hasBackDrop = true;
            obstacleDepth = d;
            // Clear capsule radius (~0.35m) beyond the back face so re-enabling physics never clips.
            landingPos = frontHit.Position + wallInDir * (d + 0.45f);
            landingPos.y = tc.Translation.y;
            break;
        }
    }

    Kite::ChooserEvalContext ctx;
    ctx.SetFloat("ObstacleHeight", obstacleHeight);
    ctx.SetFloat("ObstacleDepth", obstacleDepth);
    ctx.SetFloat("EntrySpeed", horizSpeed);
    ctx.SetBool("HasBackDrop", hasBackDrop);

    Kite::ChooserEvalResult cRes{};
    std::string resolvedMontage;
    if (!EvaluateChooser("characters/UEFN_Mannequin/CHT_GASP_Traversal.kiteasset", ctx, cRes, &resolvedMontage) ||
        !cRes.Matched || resolvedMontage.empty()) {
        return false;
    }

    auto& mtg = m_TraversalMontageCache[resolvedMontage];
    if (!mtg) {
        std::string diag;
        mtg = Kite::LoadAnimationMontageResource(resolvedMontage, anim.AnimatorInstance->GetSkeleton(), "", &diag);
        if (!mtg) {
            KITE_WARN("GASP Traversal: failed loading montage '{}': {}", resolvedMontage, diag);
            return false;
        }
    }

    if (HasComponent<Kite::MotionWarpTargetComponent>()) {
        auto& mwt = GetComponent<Kite::MotionWarpTargetComponent>();
        const glm::quat targetRot = glm::angleAxis(std::atan2(wallInDir.x, wallInDir.z), glm::vec3(0.0f, 1.0f, 0.0f));
        mwt.SetTarget("TraversalFrontLedge", glm::dvec3(topHit.Position), targetRot, true, true);
        if (hasBackDrop) {
            mwt.SetTarget("TraversalLanding", glm::dvec3(landingPos), targetRot, true, true);
        }
    }

    m_TraversalMontageHandle = MontagePlay(mtg);
    if (m_TraversalMontageHandle == 0u) {
        return false;
    }
    m_IsTraversing = true;
    m_TraversalHasBackDrop = hasBackDrop;
    m_IsCrouching = false;
    m_TraversalElapsed = 0.0f;
    float sectionDur = 0.85f;
    if (!mtg->Sections.empty()) {
        sectionDur = (mtg->Sections[0].EndTime - mtg->Sections[0].StartTime) / std::max(0.1f, mtg->PlayRate);
    } else if (mtg->Clip) {
        sectionDur = mtg->Clip->GetDuration() / std::max(0.1f, mtg->PlayRate);
    }
    m_TraversalDuration = std::clamp(sectionDur, 0.55f, 1.85f);
    m_TraversalPeakLift = hasBackDrop ? std::clamp(obstacleHeight + 0.14f, 0.55f, 1.45f) : 0.06f;
    m_TraversalStartPos = tc.Translation;
    m_TraversalEndPos = hasBackDrop ? landingPos : glm::vec3(topHit.Position.x + wallInDir.x * 0.55f,
                                                             topHit.Position.y + 0.02f,
                                                             topHit.Position.z + wallInDir.z * 0.55f);
    m_TraversalStartRot = tc.Rotation;
    m_TraversalEndRot = glm::angleAxis(
        std::atan2(wallInDir.x, wallInDir.z) + glm::radians(MeshForwardYawOffsetDeg),
        glm::vec3(0.0f, 1.0f, 0.0f));
    if (HasComponent<Kite::CharacterControllerComponent>()) {
        auto& ccc = GetComponent<Kite::CharacterControllerComponent>();
        ccc.ConsumeRootMotion = false;
        ccc.EnableRootMotionSteering = false;
        ccc.PurgePendingRootMotion();
        if (ccc.RuntimeController) {
            ccc.RuntimeController->SetEnabledInSimulation(false);
            ccc.RuntimeController->SetLinearVelocity(glm::vec3(0.0f));
        }
        ccc.Velocity = glm::vec3(0.0f);
    }
    GetComponent<Kite::AnimatorComponent>().ApplyRootMotion = false;
    KITE_INFO("GASP Traversal START: {} (h={:.2f}m depth={:.2f}m backdrop={} speed={:.2f} dur={:.2f}s peak={:.2f}m)",
              resolvedMontage, obstacleHeight, obstacleDepth, hasBackDrop, horizSpeed, m_TraversalDuration, m_TraversalPeakLift);
    return true;
}

void GASPControlScript::UpdateActiveTraversal(float dt) {
    if (!m_IsTraversing) return;
    m_TraversalElapsed += dt;
    const float u = std::clamp(m_TraversalElapsed / std::max(0.1f, m_TraversalDuration), 0.0f, 1.0f);
    auto smoothStep01 = [](float e0, float e1, float x) {
        const float t = std::clamp((x - e0) / std::max(1e-5f, e1 - e0), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    };
    glm::vec3 nextPos(0.0f);
    if (m_TraversalHasBackDrop) {
        const float smoothU = smoothStep01(0.0f, 1.0f, u);
        nextPos = glm::mix(m_TraversalStartPos, m_TraversalEndPos, smoothU);
        if (u < 1.0f) {
            nextPos.y += std::sin(u * 3.14159265f) * m_TraversalPeakLift;
        }
    } else {
        const float uXZ = smoothStep01(0.22f, 1.0f, u);
        const float uY = smoothStep01(0.0f, 0.72f, u);
        nextPos.x = glm::mix(m_TraversalStartPos.x, m_TraversalEndPos.x, uXZ);
        nextPos.z = glm::mix(m_TraversalStartPos.z, m_TraversalEndPos.z, uXZ);
        nextPos.y = glm::mix(m_TraversalStartPos.y, m_TraversalEndPos.y, uY);
        if (u < 1.0f) {
            nextPos.y += std::sin(u * 3.14159265f) * m_TraversalPeakLift;
        }
    }
    const glm::quat nextRot = glm::slerp(m_TraversalStartRot, m_TraversalEndRot, smoothStep01(0.0f, 0.35f, u));
    auto& tc = GetComponent<Kite::TransformComponent>();
    tc.Translation = nextPos;
    tc.Rotation = nextRot;
    if (HasComponent<Kite::CharacterControllerComponent>()) {
        auto& ccc = GetComponent<Kite::CharacterControllerComponent>();
        ccc.Velocity = glm::vec3(0.0f);
        if (ccc.RuntimeController) {
            ccc.RuntimeController->SetPosition(nextPos);
            ccc.RuntimeController->SetRotation(nextRot);
            ccc.RuntimeController->SetLinearVelocity(glm::vec3(0.0f));
        }
    }
    if (u >= 1.0f || !IsMontageActive(m_TraversalMontageHandle)) {
        if (m_TraversalMontageHandle != 0u && IsMontageActive(m_TraversalMontageHandle)) {
            MontageStop(m_TraversalMontageHandle, 0.12f);
        }
        tc.Translation = m_TraversalEndPos;
        tc.Rotation = m_TraversalEndRot;
        if (HasComponent<Kite::CharacterControllerComponent>()) {
            auto& ccc = GetComponent<Kite::CharacterControllerComponent>();
            if (ccc.RuntimeController) {
                ccc.RuntimeController->SetEnabledInSimulation(true);
                ccc.RuntimeController->SetPosition(m_TraversalEndPos);
                ccc.RuntimeController->SetRotation(m_TraversalEndRot);
                ccc.RuntimeController->SetLinearVelocity(glm::vec3(0.0f));
            }
            ccc.Velocity = glm::vec3(0.0f);
        }
        if (HasComponent<Kite::MotionTrajectoryComponent>()) {
            GetComponent<Kite::MotionTrajectoryComponent>().Reset();
        }
        PlaySoundCue("audio/cues/SC_Land_Generic.kiteasset", m_TraversalEndPos, 0.72f, 1.0f);
        m_IsTraversing = false;
        m_TraversalMontageHandle = 0u;
    }
}

void GASPControlScript::EnsureWeaponMontagesLoaded() {
    if (m_WeaponMontagesLoaded || !HasComponent<Kite::AnimatorComponent>()) {
        return;
    }
    const auto& anim = GetComponent<Kite::AnimatorComponent>();
    if (!anim.AnimatorInstance || !anim.AnimatorInstance->GetSkeleton()) {
        return;
    }
    const auto skel = anim.AnimatorInstance->GetSkeleton();
    m_MtgPistolFire = Kite::LoadAnimationMontageResource("characters/UEFN_Mannequin/montages/MTG_GASP_Pistol_Fire.kiteasset", skel, "", nullptr);
    m_MtgPistolReload = Kite::LoadAnimationMontageResource("characters/UEFN_Mannequin/montages/MTG_GASP_Pistol_Reload.kiteasset", skel, "", nullptr);
    m_MtgRifleFire = Kite::LoadAnimationMontageResource("characters/UEFN_Mannequin/montages/MTG_GASP_Rifle_Fire.kiteasset", skel, "", nullptr);
    m_MtgRifleReload = Kite::LoadAnimationMontageResource("characters/UEFN_Mannequin/montages/MTG_GASP_Rifle_Reload.kiteasset", skel, "", nullptr);
    m_WeaponMontagesLoaded = true;
}

void GASPControlScript::SyncWeaponVisuals() {
    auto* sceneData = GetEntity().GetSceneData();
    if (!sceneData) return;
    auto view = sceneData->GetRegistry().view<Kite::TagComponent, Kite::SkeletalMeshComponent>();
    for (auto e : view) {
        const auto& tag = view.get<Kite::TagComponent>(e).Tag;
        if (tag == "Weapon_Pistol") {
            const bool vis = (m_WeaponStance == 1 && !m_IsTraversing);
            view.get<Kite::SkeletalMeshComponent>(e).Visible = vis;
            m_PistolEntity = Kite::Entity{ e, sceneData };
            if (auto* ac = sceneData->GetRegistry().try_get<Kite::AnimatorComponent>(e)) {
                ac->Playing = vis;
            }
        } else if (tag == "Weapon_Rifle") {
            const bool vis = (m_WeaponStance == 2 && !m_IsTraversing);
            view.get<Kite::SkeletalMeshComponent>(e).Visible = vis;
            m_RifleEntity = Kite::Entity{ e, sceneData };
            if (auto* ac = sceneData->GetRegistry().try_get<Kite::AnimatorComponent>(e)) {
                ac->Playing = vis;
            }
        }
    }
    if (HasComponent<Kite::HandIKComponent>()) {
        GetComponent<Kite::HandIKComponent>().Enabled = (m_WeaponStance == 2 && !m_IsTraversing);
    }
}

void GASPControlScript::SetWeaponStance(int32_t stance) {
    if (m_WeaponStance == stance) return;
    m_WeaponStance = std::clamp(stance, 0, 2);
    EnsureWeaponMontagesLoaded();
    SyncWeaponVisuals();
    KITE_INFO("GASPControlScript: WeaponOverlay = {}",
              m_WeaponStance == 0 ? "Unarmed" : (m_WeaponStance == 1 ? "Pistol" : "Rifle"));
}

void GASPControlScript::UpdateWeaponOverlayWeights(float dt) {
    const float targetPistol = (!m_IsTraversing && m_WeaponStance == 1) ? 1.0f : 0.0f;
    const float targetRifle = (!m_IsTraversing && m_WeaponStance == 2) ? 1.0f : 0.0f;
    const float alpha = std::clamp(1.0f - std::exp(-12.0f * dt), 0.0f, 1.0f);
    m_PistolOverlayWeight = glm::mix(m_PistolOverlayWeight, targetPistol, alpha);
    m_RifleOverlayWeight = glm::mix(m_RifleOverlayWeight, targetRifle, alpha);
    if (HasComponent<Kite::AnimatorComponent>()) {
        auto& anim = GetComponent<Kite::AnimatorComponent>();
        anim.SetFloat("PistolOverlayWeight", m_PistolOverlayWeight);
        anim.SetFloat("RifleOverlayWeight", m_RifleOverlayWeight);
        anim.SetFloat("WeaponOverlayWeight", std::max(m_PistolOverlayWeight, m_RifleOverlayWeight));
    }
}

namespace {

    glm::quat QuatFromUpYLocal(const glm::vec3& upDir) {
        const glm::vec3 up = (glm::dot(upDir, upDir) > 1e-6f) ? glm::normalize(upDir) : glm::vec3(0.0f, 1.0f, 0.0f);
        const glm::vec3 ref(0.0f, 1.0f, 0.0f);
        const float d = glm::clamp(glm::dot(ref, up), -1.0f, 1.0f);
        if (d > 0.9999f) return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        if (d < -0.9999f) return glm::angleAxis(3.14159265f, glm::vec3(1.0f, 0.0f, 0.0f));
        return glm::normalize(glm::quat(1.0f + d, glm::cross(ref, up)));
    }

} // namespace

void GASPControlScript::EnsureBulletDecalPool() {
    if (m_BulletDecalPoolReady) return;
    auto* sceneData = GetEntity().GetSceneData();
    if (!sceneData) return;
    for (size_t i = 0; i < m_BulletDecalPool.size(); ++i) {
        auto ent = sceneData->CreateEntity("FX_GASP_BulletHole_" + std::to_string(i));
        auto& dv = ent.AddComponent<Kite::DecalVolumeComponent>();
        dv.MaterialPath = "materials/M_Decal_BulletHole.kiteasset";
        dv.Enabled = false;
        if (ent.HasComponent<Kite::EntityStateComponent>()) {
            auto& es = ent.GetComponent<Kite::EntityStateComponent>();
            es.VisibleSelf = false;
            es.VisibleInHierarchy = false;
        }
        m_BulletDecalPool[i] = ent;
    }
    m_BulletDecalPoolReady = true;
}

void GASPControlScript::PlaceBulletDecal(const glm::vec3& hitPos, const glm::vec3& hitNormal, bool isRifle) {
    EnsureBulletDecalPool();
    if (!m_BulletDecalPoolReady) return;
    Kite::Entity decalEnt = m_BulletDecalPool[m_BulletDecalCursor];
    m_BulletDecalCursor = (m_BulletDecalCursor + 1u) % static_cast<uint32_t>(m_BulletDecalPool.size());
    if (!decalEnt) return;
    m_VfxRngState = m_VfxRngState * 1664525u + 1013904223u;
    const float roll = static_cast<float>(m_VfxRngState & 0xFFFFu) / 65535.0f * 6.2831853f;
    const float radius = isRifle ? 0.085f : 0.065f;
    Kite::DecalProjectionHelper::ApplyToEntity(
        decalEnt, hitPos, hitNormal, glm::vec3(radius, radius, 0.06f),
        0.0f, glm::vec3(0.0f, 1.0f, 0.0f), roll);
    if (decalEnt.HasComponent<Kite::DecalVolumeComponent>()) {
        decalEnt.GetComponent<Kite::DecalVolumeComponent>().Enabled = true;
    }
    if (decalEnt.HasComponent<Kite::EntityStateComponent>()) {
        auto& es = decalEnt.GetComponent<Kite::EntityStateComponent>();
        es.VisibleSelf = true;
        es.VisibleInHierarchy = true;
    }
}

void GASPControlScript::TryFireWeapon(const glm::vec3& camForward) {
    if (m_WeaponStance == 0 || m_IsTraversing || m_FireCooldown > 0.0f) return;
    EnsureWeaponMontagesLoaded();
    const bool isPistol = (m_WeaponStance == 1);
    const auto& fireMtg = isPistol ? m_MtgPistolFire : m_MtgRifleFire;
    if (fireMtg) {
        MontagePlay(fireMtg);
    }
    Kite::Entity weapEnt = isPistol ? m_PistolEntity : m_RifleEntity;
    if (weapEnt && weapEnt.HasComponent<Kite::AnimatorComponent>()) {
        auto& wAnim = weapEnt.GetComponent<Kite::AnimatorComponent>();
        if (wAnim.AnimatorInstance) {
            wAnim.Playing = true;
            wAnim.AnimatorInstance->SetTrigger("Fire");
        }
    }
    m_FireCooldown = isPistol ? 0.22f : 0.11f;

    const auto& tc = GetComponent<Kite::TransformComponent>();
    const glm::vec3 muzzlePos = tc.Translation + glm::vec3(0.0f, 1.38f, 0.0f) + camForward * 0.65f;
    PlaySoundCue(isPistol ? "audio/cues/SC_Pistol_Fire.kiteasset" : "audio/cues/SC_Rifle_Fire.kiteasset",
                 muzzlePos, 0.85f, 1.0f);

    if (auto* sceneData = GetEntity().GetSceneData()) {
        if (auto* rtScene = sceneData->GetRuntimeScene()) {
            auto* physScene = rtScene->GetPhysicsScene();
            m_VfxRngState = m_VfxRngState * 1664525u + 1013904223u;
            const uint32_t seed1 = 1u + m_VfxRngState;
            rtScene->GetVFXSystem().SpawnTransientEffectByAsset(
                Kite::UUID(0),
                "vfx/VFX_MuzzleFlash.kiteasset",
                muzzlePos,
                QuatFromUpYLocal(camForward),
                glm::vec3(isPistol ? 0.85f : 1.15f),
                10,
                seed1,
                physScene);

            if (physScene) {
                Kite::PhysicsQueryFilter filter{};
                filter.TriggerMode = Kite::QueryTriggerMode::Ignore;
                Kite::RayCastHit hit{};
                if (physScene->CastRay(muzzlePos, camForward, 60.0f, hit, filter)) {
                    m_VfxRngState = m_VfxRngState * 1664525u + 1013904223u;
                    const uint32_t seed2 = 1u + m_VfxRngState;
                    const glm::vec3 n = (glm::dot(hit.Normal, hit.Normal) > 1e-6f)
                        ? glm::normalize(hit.Normal)
                        : glm::vec3(0.0f, 1.0f, 0.0f);
                    rtScene->GetVFXSystem().SpawnTransientEffectByAsset(
                        Kite::UUID(0),
                        "vfx/VFX_ImpactSparks.kiteasset",
                        hit.Position + n * 0.015f,
                        QuatFromUpYLocal(n),
                        glm::vec3(isPistol ? 0.90f : 1.15f),
                        10,
                        seed2,
                        physScene);
                    PlaceBulletDecal(hit.Position, n, !isPistol);
                }
            }
        }
    }
}

void GASPControlScript::TryReloadWeapon() {
    if (m_WeaponStance == 0 || m_IsTraversing) return;
    EnsureWeaponMontagesLoaded();
    const bool isPistol = (m_WeaponStance == 1);
    const auto& reloadMtg = isPistol ? m_MtgPistolReload : m_MtgRifleReload;
    if (reloadMtg) {
        MontagePlay(reloadMtg);
    }
    Kite::Entity weapEnt = isPistol ? m_PistolEntity : m_RifleEntity;
    if (weapEnt && weapEnt.HasComponent<Kite::AnimatorComponent>()) {
        auto& wAnim = weapEnt.GetComponent<Kite::AnimatorComponent>();
        if (wAnim.AnimatorInstance) {
            wAnim.Playing = true;
            wAnim.AnimatorInstance->SetTrigger("Reload");
        }
    }
    if (HasComponent<Kite::TransformComponent>()) {
        PlaySoundCue(isPistol ? "audio/cues/SC_Pistol_ReloadOut.kiteasset" : "audio/cues/SC_Rifle_ReloadOut.kiteasset",
                     GetComponent<Kite::TransformComponent>().Translation, 0.8f, 1.0f);
    }
}

void GASPControlScript::OnLateUpdate(Kite::Timestep ts) {
    (void)ts;
}

void GASPControlScript::OnFixedUpdate(Kite::Timestep ts) {
    const float dt = std::max(0.0f, ts.GetSeconds());
    if (!HasComponent<Kite::CharacterControllerComponent>() ||
        !HasComponent<Kite::TransformComponent>() ||
        !HasComponent<Kite::PawnControlInputComponent>()) {
        return;
    }

    UpdatePoseFeatureHistory(dt);

    auto& ccc = GetComponent<Kite::CharacterControllerComponent>();
    auto& tc = GetComponent<Kite::TransformComponent>();
    auto& pawn = GetComponent<Kite::PawnControlInputComponent>();
    ccc.OrientRotationToMovement = false;

    const bool gameplayBlocked = Kite::Input::IsGameplayInputBlocked();
    m_TelemetryCooldown = std::max(0.0f, m_TelemetryCooldown - dt);

    if (!gameplayBlocked) {
        if (Kite::Input::IsKeyJustPressed(Kite::KeyCode::Tab)) {
            StrafeMode = !StrafeMode;
            KITE_INFO("GASPControlScript: StrafeMode = {}", StrafeMode ? "ON" : "OFF (Orient-to-Movement)");
        }
        if (Kite::Input::IsKeyJustPressed(Kite::KeyCode::C) || Kite::Input::IsKeyJustPressed(Kite::KeyCode::LeftControl)) {
            m_IsCrouching = !m_IsCrouching;
        }
        if (Kite::Input::IsKeyJustPressed(Kite::KeyCode::F1) && HasComponent<Kite::FootIKComponent>()) {
            m_FootIKUserEnabled = !m_FootIKUserEnabled;
            KITE_INFO("GASPControlScript: FootIK = {}", m_FootIKUserEnabled ? "ON" : "OFF");
        }
        if (Kite::Input::IsKeyJustPressed(Kite::KeyCode::F2)) {
            EnableRootMotionSteering = !EnableRootMotionSteering;
            ccc.ConsumeRootMotion = EnableRootMotionSteering;
            ccc.EnableRootMotionSteering = EnableRootMotionSteering;
            ccc.RootMotionMaxSteerDegPerSec = RootMotionMaxSteerDegPerSec;
            ccc.RootMotionSteerWeight = RootMotionSteerWeight;
            if (HasComponent<Kite::AnimatorComponent>()) {
                GetComponent<Kite::AnimatorComponent>().ApplyRootMotion = EnableRootMotionSteering;
            }
            KITE_INFO("GASPControlScript: RootMotionSteering = {}", EnableRootMotionSteering ? "ON" : "OFF");
        }
        if (Kite::Input::IsKeyJustPressed(Kite::KeyCode::I)) {
            const auto res = GetLastMotionMatchResult();
            std::string activeDbName = "<state-default>";
            uint32_t layerCount = 0u;
            Kite::PoseSearchCostBreakdown bd{};
            if (HasComponent<Kite::AnimatorComponent>()) {
                const auto& anim = GetComponent<Kite::AnimatorComponent>();
                if (anim.AnimatorInstance && anim.AnimatorInstance->GetStateMachine()) {
                    const auto& inst = anim.AnimatorInstance->GetStateMachine()->GetInstanceState();
                    if (const auto& db = inst.GetActivePoseSearchDatabase()) {
                        activeDbName = db->GetName();
                    }
                    layerCount = inst.GetMotionMatchBlendStack().GetActiveLayerCount();
                    bd = inst.GetLastMotionMatchCostBreakdown();
                }
            }
            KITE_INFO("GASP MM2.0: db={} clipIdx={} time={:.3f}s cost={:.3f} layers={} (past={:.2f} fut={:.2f} pose={:.2f} vel={:.2f} cont={:.2f} win={:.2f}) nodes={} cands={}",
                      activeDbName, GetMotionMatchActiveClipIndex(), GetMotionMatchActiveTime(),
                      res.Cost, layerCount, bd.PastTrajectoryCost, bd.FutureTrajectoryCost,
                      bd.PoseCost, bd.VelocityCost, bd.ContinuingBias, bd.WindowBias,
                      res.NodesVisited, res.CandidatesEvaluated);
        }
    }

    if (!m_MotionMatchConfigured && HasComponent<Kite::AnimatorComponent>()) {
        auto& anim = GetComponent<Kite::AnimatorComponent>();
        if (anim.AnimatorInstance && anim.AnimatorInstance->GetStateMachine()) {
            auto& inst = anim.AnimatorInstance->GetStateMachine()->GetMutableInstanceState();
            inst.ConfigureMotionMatchBlendStack(4u, Kite::BlendStackCurveMode::SmoothStep);
            inst.SetMotionMatchBlendMode(Kite::MotionMatchBlendMode::CrossfadeStack);
            // Exact UE5.4 GASP FastFeet+Root_Weight BlendProfile (timeScale = 1 / weight).
            inst.SetMotionMatchBlendProfile({
                { "root", 0.15f },
                { "ik_foot_root", 0.67f }, { "ik_foot_l", 0.67f }, { "ik_foot_r", 0.67f },
                { "thigh_l", 0.67f }, { "calf_l", 0.67f },
                { "calf_twist_01_l", 0.67f }, { "calf_twist_02_l", 0.67f },
                { "foot_l", 0.67f }, { "ball_l", 0.67f }, { "thigh_twist_01_l", 0.67f },
                { "thigh_r", 0.67f }, { "calf_r", 0.67f },
                { "calf_twist_01_r", 0.67f }, { "calf_twist_02_r", 0.67f },
                { "foot_r", 0.67f }, { "ball_r", 0.67f }, { "thigh_twist_01_r", 0.67f }
            });
            inst.SetDeadBlendDecayRate(10.0f);
            inst.SetMotionMatchInterruptMode(
                Kite::MotionMatchInterruptMode::InterruptOnDatabaseChange);
            inst.ConfigureMotionMatchPlayRateWarping(true, 0.85f, 1.15f, 12.0f);
            KITE_INFO("GASP MM2.0: UE5.4 PlayRate [0.85..1.15], MaxActiveBlends=4 SmoothStep, FastFeet+Root_Weight");
            const bool initRM = EnableRootMotionSteering && ccc.IsGrounded;
            ccc.ConsumeRootMotion = initRM;
            ccc.EnableRootMotionSteering = initRM;
            ccc.UsePredictiveRootMotionSteering = true;
            ccc.RootMotionYawLookAheadSeconds = 0.35f;
            ccc.RootMotionMaxSteerDegPerSec = RootMotionMaxSteerDegPerSec;
            ccc.RootMotionSteerWeight = RootMotionSteerWeight;
            anim.ApplyRootMotion = initRM;
            m_MotionMatchConfigured = true;
        }
    }

    if (HasComponent<Kite::FootIKComponent>()) {
        GetComponent<Kite::FootIKComponent>().Enabled = m_FootIKUserEnabled && ccc.IsGrounded && !m_IsTraversing;
    }

    m_FireCooldown = std::max(0.0f, m_FireCooldown - dt);
    UpdateWeaponOverlayWeights(dt);

    if (m_IsTraversing) {
        m_PrevHorizVel = glm::vec3(0.0f);
        ccc.ConsumeRootMotion = false;
        ccc.EnableRootMotionSteering = false;
        ccc.PurgePendingRootMotion();
        if (HasComponent<Kite::AnimatorComponent>()) {
            GetComponent<Kite::AnimatorComponent>().ApplyRootMotion = false;
        }
        UpdateActiveTraversal(dt);
        if (!m_IsTraversing) {
            ccc.ConsumeRootMotion = EnableRootMotionSteering;
            ccc.EnableRootMotionSteering = EnableRootMotionSteering;
            if (HasComponent<Kite::AnimatorComponent>()) {
                GetComponent<Kite::AnimatorComponent>().ApplyRootMotion = EnableRootMotionSteering;
            }
            SyncWeaponVisuals();
        }
        if (HasComponent<Kite::AnimatorComponent>()) {
            GetComponent<Kite::AnimatorComponent>().SetBool("IsTraversing", m_IsTraversing);
        }
        return;
    }

    if (!gameplayBlocked) {
        if (Kite::Input::IsKeyJustPressed(Kite::KeyCode::D1)) SetWeaponStance(0);
        if (Kite::Input::IsKeyJustPressed(Kite::KeyCode::D2)) SetWeaponStance(1);
        if (Kite::Input::IsKeyJustPressed(Kite::KeyCode::D3)) SetWeaponStance(2);
        if (Kite::Input::IsKeyJustPressed(Kite::KeyCode::R)) TryReloadWeapon();
    }

    // Camera orbit via locked cursor, right mouse drag, or Q/E
    const bool allowMouseLook = !gameplayBlocked &&
        ((Kite::Input::GetCursorMode() == Kite::CursorMode::Locked) ||
         Kite::Input::IsMouseButtonPressed(Kite::MouseCode::ButtonRight));
    if (allowMouseLook) {
        const auto delta = Kite::Input::GetMouseDelta();
        const float signX = InvertMouseX ? -1.0f : 1.0f;
        const float signY = InvertMouseY ? -1.0f : 1.0f;
        pawn.ControlEulerDeg.y -= delta.first * MouseSensitivity * signX;
        pawn.ControlEulerDeg.x = std::clamp(pawn.ControlEulerDeg.x - delta.second * MouseSensitivity * signY, -55.0f, 40.0f);
    }
    if (!gameplayBlocked && Kite::Input::IsKeyPressed(Kite::KeyCode::Q)) {
        pawn.ControlEulerDeg.y += 90.0f * dt;
    }
    if (!gameplayBlocked && Kite::Input::IsKeyPressed(Kite::KeyCode::E)) {
        pawn.ControlEulerDeg.y -= 90.0f * dt;
    }

    // Movement input
    float forwardInput = 0.0f;
    float rightInput = 0.0f;
    if (!gameplayBlocked) {
        if (Kite::Input::IsKeyPressed(Kite::KeyCode::W) || Kite::Input::IsKeyPressed(Kite::KeyCode::Up)) forwardInput += 1.0f;
        if (Kite::Input::IsKeyPressed(Kite::KeyCode::S) || Kite::Input::IsKeyPressed(Kite::KeyCode::Down)) forwardInput -= 1.0f;
        if (Kite::Input::IsKeyPressed(Kite::KeyCode::D) || Kite::Input::IsKeyPressed(Kite::KeyCode::Right)) rightInput += 1.0f;
        if (Kite::Input::IsKeyPressed(Kite::KeyCode::A) || Kite::Input::IsKeyPressed(Kite::KeyCode::Left)) rightInput -= 1.0f;
    }

    const bool walkHeld = !gameplayBlocked &&
        (Kite::Input::IsKeyPressed(Kite::KeyCode::LeftAlt) || Kite::Input::IsKeyPressed(Kite::KeyCode::RightAlt));
    const bool sprintHeld = !gameplayBlocked && !walkHeld && !m_IsCrouching &&
        (Kite::Input::IsKeyPressed(Kite::KeyCode::LeftShift) || Kite::Input::IsKeyPressed(Kite::KeyCode::RightShift));
    const bool jumpPressed = !gameplayBlocked && Kite::Input::IsKeyJustPressed(Kite::KeyCode::Space);

    glm::vec2 moveAxis(rightInput, -forwardInput);
    if (glm::length(moveAxis) > 1.0f) {
        moveAxis = glm::normalize(moveAxis);
    }

    const float targetSpeed = m_IsCrouching
        ? CrouchSpeed
        : (sprintHeld ? SprintSpeed : (walkHeld ? WalkSpeed : RunSpeed));

    pawn.MoveAxis = moveAxis;
    pawn.SprintHeld = sprintHeld;
    ccc.WalkSpeed = targetSpeed;
    ccc.RunSpeed = SprintSpeed;

    // Camera view basis (Kite cameras look down -Z)
    const float yawRad = glm::radians(pawn.ControlEulerDeg.y);
    const glm::vec3 camViewForward(-std::sin(yawRad), 0.0f, -std::cos(yawRad));
    const glm::vec3 camRight(std::cos(yawRad), 0.0f, -std::sin(yawRad));

    const glm::vec3 wishWorld = camRight * moveAxis.x + (-camViewForward) * moveAxis.y;
    const float wishLen = glm::length(wishWorld);
    const glm::vec3 wishDir = (wishLen > 0.05f) ? (wishWorld / wishLen) : glm::vec3(0.0f);
    const glm::vec3 desiredHorizVel = wishDir * (wishLen > 0.05f ? targetSpeed : 0.0f);
    const glm::vec3 curHorizVel(ccc.Velocity.x, 0.0f, ccc.Velocity.z);
    const float horizSpeed = glm::length(curHorizVel);
    const glm::vec3 velDir = (horizSpeed > 0.25f) ? (curHorizVel / horizSpeed) : m_DesiredFaceDir;
    const float velWishDot = (wishLen > 0.05f && horizSpeed > 0.25f) ? glm::dot(velDir, wishDir) : 1.0f;
    const glm::quat preBasisRot =
        glm::angleAxis(glm::radians(-MeshForwardYawOffsetDeg), glm::vec3(0.0f, 1.0f, 0.0f)) * tc.Rotation;
    const glm::vec3 preFwdRaw = preBasisRot * glm::vec3(0.0f, 0.0f, 1.0f);
    const glm::vec3 preFaceDir = (std::hypot(preFwdRaw.x, preFwdRaw.z) > 1e-4f)
        ? glm::normalize(glm::vec3(preFwdRaw.x, 0.0f, preFwdRaw.z))
        : m_DesiredFaceDir;
    const float faceWishDot = (wishLen > 0.05f) ? glm::dot(preFaceDir, wishDir) : 1.0f;
    const float faceWishCrossY = (wishLen > 0.05f)
        ? (preFaceDir.x * wishDir.z - preFaceDir.z * wishDir.x)
        : 0.0f;

    const int32_t gait = (wishLen <= 0.05f)
        ? 0
        : (walkHeld ? 1 : (sprintHeld ? 3 : 2));

    // Grace ticks while Jolt settles GASPHero onto GymFloor on frame 1 so LandStand never triggers on Play.
    const bool effectiveGrounded = ccc.IsGrounded || (m_SpawnGraceTicks > 0 && !jumpPressed);
    if (m_SpawnGraceTicks > 0) {
        --m_SpawnGraceTicks;
    }

    // Clear transient ground turn/start states while airborne so Jump stays clean.
    if (!effectiveGrounded) {
        m_IsPivoting = false;
        m_PivotHoldTimer = 0.0f;
        m_IsStarting = false;
        m_StartHoldTimer = 0.0f;
        m_StartGait = 0;
    }

    // Pivot state machine for sharp Orient-to-Movement reversals (e.g. A <-> D).
    // Lock a consistent turn sign at pivot entry and prevent endless hold-timer resets.
    m_PivotHoldTimer = std::max(0.0f, m_PivotHoldTimer - dt);
    m_PivotCooldown = std::max(0.0f, m_PivotCooldown - dt);
    const bool sharpReversal = effectiveGrounded && !StrafeMode && !m_IsCrouching && wishLen > 0.05f &&
                               horizSpeed > 1.35f && velWishDot < -0.35f;
    if (sharpReversal && !m_IsPivoting && m_PivotCooldown <= 0.0f) {
        const float faceWishYawCross = preFaceDir.z * wishDir.x - preFaceDir.x * wishDir.z;
        const float camTowardYawCross = preFaceDir.x * camViewForward.z - preFaceDir.z * camViewForward.x;
        m_PivotTurnSign = (std::abs(faceWishYawCross) > 0.08f)
            ? ((faceWishYawCross > 0.0f) ? 1.0f : -1.0f)
            : ((camTowardYawCross >= 0.0f) ? 1.0f : -1.0f);
        m_IsPivoting = true;
        m_PivotHoldTimer = 1.15f;
    } else if (m_IsPivoting) {
        const bool turnFinished = (faceWishDot > 0.78f && velWishDot > 0.65f);
        const bool reAlignedLowSpeed = (faceWishDot > 0.85f && horizSpeed < 0.8f);
        if (StrafeMode || m_IsCrouching || wishLen <= 0.05f || turnFinished || reAlignedLowSpeed || m_PivotHoldTimer <= 0.0f) {
            m_IsPivoting = false;
            m_PivotHoldTimer = 0.0f;
            m_PivotCooldown = 0.18f;
        }
    }

    // Start state machine for Orient-to-Movement Walk (gait==1) and Run (gait==2) starts from Idle.
    if (effectiveGrounded && !StrafeMode && !m_IsCrouching && !m_IsPivoting && (gait == 1 || gait == 2) && !m_PrevWishActive && horizSpeed < 1.2f) {
        m_IsStarting = true;
        m_StartGait = gait;
        m_StartHoldTimer = (gait == 1) ? 0.50f : 0.55f;
    } else if (m_IsStarting) {
        m_StartHoldTimer = std::max(0.0f, m_StartHoldTimer - dt);
        const float exitSpeed = (m_StartGait == 1) ? 1.65f : 3.2f;
        if (StrafeMode || m_IsCrouching || m_IsPivoting || wishLen <= 0.05f || gait != m_StartGait ||
            m_StartHoldTimer <= 0.0f || (horizSpeed > exitSpeed && faceWishDot > 0.80f)) {
            m_IsStarting = false;
            m_StartHoldTimer = 0.0f;
            m_StartGait = 0;
        }
    }
    m_PrevWishActive = (wishLen > 0.05f);

    // Sync dynamic Root Motion steering weights (UE5 GASP-style).
    // Disable horizontal Root Motion while airborne so Jump preserves true physics momentum.
    const bool applyGroundedRootMotion = EnableRootMotionSteering && effectiveGrounded && !m_IsTraversing;
    ccc.ConsumeRootMotion = applyGroundedRootMotion;
    ccc.EnableRootMotionSteering = applyGroundedRootMotion;
    if (HasComponent<Kite::AnimatorComponent>()) {
        auto& animRM = GetComponent<Kite::AnimatorComponent>();
        animRM.ApplyRootMotion = applyGroundedRootMotion;
        animRM.PlaybackSpeed = 1.0f;
        if (animRM.AnimatorInstance && animRM.AnimatorInstance->GetStateMachine()) {
            auto& inst = animRM.AnimatorInstance->GetStateMachine()->GetMutableInstanceState();
            inst.SetMotionMatchGroundSpeed(horizSpeed);
            inst.SetMotionMatchInterruptMode(Kite::MotionMatchInterruptMode::InterruptOnDatabaseChange);
            if (gait == 0 && horizSpeed > 0.20f && effectiveGrounded && !m_IsTraversing) {
                const float stopFric = ccc.Settings.UseSeparateBrakingFriction
                    ? ccc.Settings.BrakingFriction
                    : ccc.Settings.GroundFriction;
                const float effDecel = ccc.Settings.GroundDeceleration + 0.5f * stopFric * horizSpeed;
                const float stopDist = Kite::DistanceMatching::ComputeStoppingDistance(
                    horizSpeed, effDecel);
                inst.ConfigureMotionMatchDistanceMatching(
                    Kite::DistanceMatchMode::ToTarget, stopDist, "Distance", 0.35f, 2.2f);
            } else if (m_IsStarting && effectiveGrounded && !m_IsTraversing) {
                inst.ConfigureMotionMatchDistanceMatching(
                    Kite::DistanceMatchMode::AdvanceByDistance, horizSpeed * dt, "Distance", 0.55f, 1.8f);
            } else {
                inst.ConfigureMotionMatchDistanceMatching(Kite::DistanceMatchMode::None, 0.0f);
            }
        }
    }
    if (EnableRootMotionSteering) {
        if (StrafeMode) {
            ccc.RootMotionMaxSteerDegPerSec = 0.0f;
            ccc.RootMotionSteerWeight = 0.50f;
        } else if (m_IsPivoting) {
            const bool brakingEntry = (velWishDot < -0.20f && horizSpeed > 1.8f);
            ccc.RootMotionMaxSteerDegPerSec = brakingEntry ? 45.0f : 220.0f;
            ccc.RootMotionSteerWeight = brakingEntry ? 0.15f : 0.65f;
        } else if (m_IsStarting) {
            ccc.RootMotionMaxSteerDegPerSec = (faceWishDot < 0.50f) ? 45.0f : RootMotionMaxSteerDegPerSec;
            ccc.RootMotionSteerWeight = (faceWishDot < 0.50f) ? 0.15f : RootMotionSteerWeight;
        } else {
            ccc.RootMotionMaxSteerDegPerSec = RootMotionMaxSteerDegPerSec;
            ccc.RootMotionSteerWeight = RootMotionSteerWeight;
        }
    }

    // Facing rotation: in Orient-to-Movement with Root Motion ON, SceneCharacterBridge owns
    // capsule yaw from RootMotion.YawDelta + bounded steering (no manual double-rotation).
    // When manual facing control runs, use bounded constant-rate yaw synchronized 1:1 with MotionTrajectoryComponent.
    glm::vec3 targetFaceDir = m_DesiredFaceDir;
    const bool manualFacingControl = StrafeMode || !applyGroundedRootMotion;
    if (StrafeMode) {
        targetFaceDir = camViewForward;
    } else if (wishLen > 0.05f) {
        if (!effectiveGrounded) {
            targetFaceDir = wishDir;
        } else if (velWishDot < -0.35f && horizSpeed > 1.80f) {
            targetFaceDir = velDir; // Hold current facing through braking phase before turning
        } else {
            targetFaceDir = wishDir;
        }
    }
    if (glm::length(targetFaceDir) > 1e-4f) {
        m_DesiredFaceDir = glm::normalize(targetFaceDir);
        if (manualFacingControl) {
            const float targetYaw = std::atan2(m_DesiredFaceDir.x, m_DesiredFaceDir.z) + glm::radians(MeshForwardYawOffsetDeg);
            const glm::vec3 curFwdRaw = tc.Rotation * glm::vec3(0.0f, 0.0f, 1.0f);
            const float curYaw = std::atan2(curFwdRaw.x, curFwdRaw.z);
            float deltaYaw = targetYaw - curYaw;
            constexpr float kPi = 3.14159265358979323846f;
            while (deltaYaw > kPi) deltaYaw -= 2.0f * kPi;
            while (deltaYaw < -kPi) deltaYaw += 2.0f * kPi;
            if (m_IsPivoting && std::abs(std::abs(deltaYaw) - kPi) < 0.20f) {
                deltaYaw = (m_PivotTurnSign >= 0.0f ? 1.0f : -1.0f) * std::abs(deltaYaw);
            }
            float turnRateDeg = 260.0f;
            if (StrafeMode) {
                turnRateDeg = 480.0f;
            } else if (!effectiveGrounded) {
                turnRateDeg = 140.0f;
            } else if (HasComponent<Kite::MotionTrajectoryComponent>()) {
                const auto& traj = GetComponent<Kite::MotionTrajectoryComponent>();
                turnRateDeg = m_IsPivoting ? traj.PivotTurnRateDegPerSec : traj.MaxTurnRateDegPerSec;
            } else if (m_IsPivoting) {
                turnRateDeg = 320.0f;
            }
            const float maxStepRad = glm::radians(std::max(10.0f, turnRateDeg)) * dt;
            const float nextYaw = curYaw + std::clamp(deltaYaw, -maxStepRad, maxStepRad);
            tc.Rotation = glm::angleAxis(nextYaw, glm::vec3(0.0f, 1.0f, 0.0f));
            if (ccc.RuntimeController) {
                ccc.RuntimeController->SetRotation(tc.Rotation);
            }
        }
    }

    const glm::quat actualBasisRot =
        glm::angleAxis(glm::radians(-MeshForwardYawOffsetDeg), glm::vec3(0.0f, 1.0f, 0.0f)) * tc.Rotation;
    const glm::vec3 actualFwdRaw = actualBasisRot * glm::vec3(0.0f, 0.0f, 1.0f);
    const glm::vec3 curFaceDir = (std::hypot(actualFwdRaw.x, actualFwdRaw.z) > 1e-4f)
        ? glm::normalize(glm::vec3(actualFwdRaw.x, 0.0f, actualFwdRaw.z))
        : m_DesiredFaceDir;

    if (!gameplayBlocked && (Kite::Input::IsKeyJustPressed(Kite::KeyCode::F) ||
                             Kite::Input::IsMouseButtonPressed(Kite::MouseCode::ButtonLeft))) {
        TryFireWeapon(camViewForward);
    }

    if (jumpPressed) {
        if (!ccc.IsGrounded || !TryStartTraversal(curFaceDir, horizSpeed)) {
            pawn.JumpRequested = true;
            m_IsCrouching = false;
        } else {
            SyncWeaponVisuals();
        }
    }

    BuildAndSubmitMotionMatchQuery(curHorizVel, desiredHorizVel, curFaceDir, m_DesiredFaceDir,
                                    ccc.Settings.GroundAcceleration, ccc.Settings.GroundDeceleration,
                                    ccc.Settings.GroundFriction, ccc.Settings.UseSeparateBrakingFriction,
                                    ccc.Settings.BrakingFriction);

    if (HasComponent<Kite::LocomotionWarpingComponent>()) {
        auto& lw = GetComponent<Kite::LocomotionWarpingComponent>();
        const bool suppressOrientWarp = StrafeMode || m_IsPivoting ||
            (m_IsStarting && faceWishDot < 0.50f) ||
            (wishLen > 0.05f && horizSpeed > 0.5f && velWishDot < 0.20f);
        lw.Enabled = effectiveGrounded && !m_IsTraversing;
        lw.Config.EnableFootLocking = effectiveGrounded && !m_IsTraversing && horizSpeed > 0.25f;
        lw.Config.EnablePelvisSpring = effectiveGrounded && !m_IsTraversing && horizSpeed > 0.25f;
        lw.Config.EnableFootRoll = effectiveGrounded && !m_IsTraversing && horizSpeed > 0.25f;
        lw.Config.ReferenceClipSpeed = targetSpeed;
        lw.Config.OrientationWeight = suppressOrientWarp ? 0.0f : 0.80f;
        lw.Config.StrideWeight = (horizSpeed > 0.25f) ? ((m_IsPivoting || m_IsStarting) ? 0.30f : 0.45f) : 0.0f;
        lw.OffsetRootConfig.UseSplitModes = true;
        lw.OffsetRootConfig.TranslationMode = Kite::OffsetRootBoneMode::Release;
        lw.OffsetRootConfig.RotationMode = (m_IsPivoting || m_IsStarting || gait == 0)
            ? Kite::OffsetRootBoneMode::Accumulate
            : Kite::OffsetRootBoneMode::Release;
        lw.OffsetRootConfig.ClampToTranslationVelocity = (horizSpeed > 0.15f);
    }

    // Drive additive Lean banking from actual lateral acceleration + turn anticipation (UE5 GASP-style).
    float targetLeanL = 0.0f;
    float targetLeanR = 0.0f;
    if (!effectiveGrounded || m_IsTraversing) {
        m_PrevHorizVel = glm::vec3(0.0f);
    } else {
        if (!StrafeMode && !m_IsCrouching && horizSpeed > 1.2f) {
            const glm::vec3 accelXZ = (dt > 1e-4f)
                ? ClampVecLength((curHorizVel - m_PrevHorizVel) / dt, 20.0f)
                : glm::vec3(0.0f);
            const glm::vec3 charRightXZ(-curFaceDir.z, 0.0f, curFaceDir.x);
            const float lateralAccel = glm::dot(accelXZ, charRightXZ);
            const float speedFactor = std::clamp((horizSpeed - 1.2f) / 3.5f, 0.0f, 1.0f);
            const float signedLean = std::clamp((lateralAccel / 14.0f) + (faceWishCrossY * 0.30f), -0.55f, 0.55f) * speedFactor;
            targetLeanR = std::max(0.0f, signedLean);
            targetLeanL = std::max(0.0f, -signedLean);
        }
        m_PrevHorizVel = curHorizVel;
    }
    const float leanAlpha = std::clamp(1.0f - std::exp(-10.0f * dt), 0.0f, 1.0f);
    m_LeanLeftWeight = glm::mix(m_LeanLeftWeight, targetLeanL, leanAlpha);
    m_LeanRightWeight = glm::mix(m_LeanRightWeight, targetLeanR, leanAlpha);

    // Drive subtle LookAtIK leading turns (wishDir when moving, camera view when idle).
    if (HasComponent<Kite::LookAtIKComponent>()) {
        auto& lookAt = GetComponent<Kite::LookAtIKComponent>();
        const glm::vec3 lookDir = (wishLen > 0.05f && !StrafeMode) ? wishDir : camViewForward;
        const bool lookAhead = !m_IsTraversing && !m_IsPivoting && !m_IsStarting &&
                               (glm::dot(curFaceDir, lookDir) > 0.15f);
        lookAt.Enabled = !m_IsTraversing;
        lookAt.TargetActive = lookAhead;
        if (lookAhead) {
            lookAt.TargetWorldPositionD = glm::dvec3(tc.Translation) + glm::dvec3(0.0, 1.65, 0.0) + glm::dvec3(lookDir) * 6.0;
        }
    }

    if (HasComponent<Kite::AnimatorComponent>()) {
        auto& anim = GetComponent<Kite::AnimatorComponent>();
        anim.SetBool("IsGrounded", effectiveGrounded);
        anim.SetBool("IsCrouching", m_IsCrouching);
        anim.SetBool("StrafeMode", StrafeMode);
        anim.SetBool("IsPivoting", m_IsPivoting);
        anim.SetBool("IsStarting", m_IsStarting);
        anim.SetFloat("VerticalVelocity", ccc.Velocity.y);
        anim.SetFloat("Speed", horizSpeed);
        anim.SetInt("Gait", gait);
        anim.SetBool("IsTraversing", m_IsTraversing);
        anim.SetFloat("LeanLeftWeight", m_LeanLeftWeight);
        anim.SetFloat("LeanRightWeight", m_LeanRightWeight);

        // Footstep & landing spatial audio synced to FootLock curves.
        m_FootstepCooldownL = std::max(0.0f, m_FootstepCooldownL - dt);
        m_FootstepCooldownR = std::max(0.0f, m_FootstepCooldownR - dt);
        if (!m_PrevGrounded && effectiveGrounded) {
            PlaySoundCue("audio/cues/SC_Land_Generic.kiteasset", tc.Translation, 0.70f, 1.0f);
        }
        m_PrevGrounded = effectiveGrounded;
        if (ccc.IsGrounded && !m_IsTraversing && horizSpeed > 0.35f &&
            anim.AnimatorInstance && anim.AnimatorInstance->GetStateMachine()) {
            const auto& inst = anim.AnimatorInstance->GetStateMachine()->GetInstanceState();
            const float lockL = inst.GetCurveValue("FootLock_L", 0.0f);
            const float lockR = inst.GetCurveValue("FootLock_R", 0.0f);
            const float vol = std::clamp(0.35f + (horizSpeed / std::max(1.0f, SprintSpeed)) * 0.40f, 0.35f, 0.75f);
            if (m_PrevFootLockL < 0.65f && lockL >= 0.65f && m_FootstepCooldownL <= 0.0f) {
                PlaySoundCue("audio/cues/SC_Footstep_L.kiteasset", tc.Translation, vol, 1.0f);
                m_FootstepCooldownL = 0.20f;
            }
            if (m_PrevFootLockR < 0.65f && lockR >= 0.65f && m_FootstepCooldownR <= 0.0f) {
                PlaySoundCue("audio/cues/SC_Footstep_R.kiteasset", tc.Translation, vol, 1.0f);
                m_FootstepCooldownR = 0.20f;
            }
            m_PrevFootLockL = lockL;
            m_PrevFootLockR = lockR;
        } else {
            m_PrevFootLockL = 0.0f;
            m_PrevFootLockR = 0.0f;
        }
    }
}

KITE_REGISTER_SCRIPT(GASPControlScript)
