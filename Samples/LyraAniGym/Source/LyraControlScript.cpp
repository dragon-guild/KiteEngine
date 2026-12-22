#include "LyraControlScript.hpp"

#include <Kite/Components.hpp>
#include <Kite/DistanceMatching.hpp>
#include <Kite/ScriptComponents.hpp>
#include <Kite/AnimationComponents.hpp>
#include <Kite/Input.hpp>
#include <Kite/KeyCodes.hpp>
#include <Kite/Log.hpp>

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>

void LyraControlScript::RegisterFields(Kite::ScriptFieldRegistry& reg) {
    reg.AddField("AutoShowcase", &LyraControlScript::AutoShowcase, "Auto-cycle Idle / 4-way Walk / 4-way Jog / Crouch (toggle: P)");
    reg.AddField("StrafeMode", &LyraControlScript::StrafeMode, "Strafe-lock facing camera (toggle: Tab)");
    reg.AddField("WalkSpeed", &LyraControlScript::WalkSpeed, 0.5f, 8.0f, "Walking speed (m/s) matching Lyra Walk clips (~3.0)");
    reg.AddField("JogSpeed", &LyraControlScript::JogSpeed, 1.5f, 12.0f, "Jogging speed (m/s) matching Lyra Jog clips (~6.0)");
    reg.AddField("CrouchSpeed", &LyraControlScript::CrouchSpeed, 0.5f, 6.0f, "Crouch walk speed (m/s) matching Lyra Crouch clips (~3.0)");
    reg.AddField("TurnSpeed", &LyraControlScript::TurnSpeed, 1.0f, 30.0f, "Facing slerp rate (1/s)");
    reg.AddField("MouseSensitivity", &LyraControlScript::MouseSensitivity, 0.02f, 2.0f, "Right-mouse camera orbit sensitivity");
    reg.AddField("InvertMouseX", &LyraControlScript::InvertMouseX, "Invert horizontal mouse look");
    reg.AddField("InvertMouseY", &LyraControlScript::InvertMouseY, "Invert vertical mouse look");
    reg.AddField("MeshForwardYawOffsetDeg", &LyraControlScript::MeshForwardYawOffsetDeg, -180.0f, 180.0f, "Extra yaw offset for skeletal rest pose forward axis");
}

void LyraControlScript::OnCreate() {
    m_IsCrouching = false;
    m_FootIKUserEnabled = true;
    m_AnimPaused = false;
    m_PlaybackSpeed = 1.0f;
    m_ShowcaseTime = 0.0f;
    m_PivotTimer = 0.0f;
    m_PivotCooldown = 0.0f;
    m_DesiredFaceDir = glm::vec3(0.0f, 0.0f, -1.0f);
    m_LastBlendParam = glm::vec2(0.0f, 0.0f);
    m_StopBlendParam = glm::vec2(0.0f, WalkSpeed);
    m_PrevPosition = glm::vec3(0.0f);
    m_HasPrevPosition = false;
    m_WasMoving = false;

    if (HasComponent<Kite::CharacterControllerComponent>()) {
        auto& ccc = GetComponent<Kite::CharacterControllerComponent>();
        ccc.WalkSpeed = WalkSpeed;
        ccc.RunSpeed = JogSpeed;
        ccc.TurnSmoothing = TurnSpeed;
        ccc.OrientRotationToMovement = false;
    }
    if (!HasComponent<Kite::PawnControlInputComponent>()) {
        auto& pawn = GetEntity().AddComponent<Kite::PawnControlInputComponent>();
        pawn.ControlEulerDeg = { -14.0f, 0.0f, 0.0f };
    }
    if (HasComponent<Kite::AnimatorComponent>()) {
        auto& anim = GetComponent<Kite::AnimatorComponent>();
        anim.Playing = true;
        anim.PlaybackSpeed = 1.0f;
        anim.SetFloat("Speed", 0.0f);
        anim.SetFloat("ForwardSpeed", 0.0f);
        anim.SetFloat("StrafeSpeed", 0.0f);
        anim.SetFloat("StopStrafeSpeed", 0.0f);
        anim.SetFloat("StopForwardSpeed", WalkSpeed);
        anim.SetFloat("StopDistance", 0.0f);
        anim.SetFloat("PivotDistance", 0.0f);
        anim.SetFloat("MoveDistanceDelta", 0.0f);
        anim.SetBool("IsMoving", false);
        anim.SetBool("IsPivoting", false);
        anim.SetBool("IsCrouching", false);
    }

    KITE_INFO("LyraControlScript ready: WASD move, Shift jog, C crouch, Space jump, Click/RMB/Q/E camera, Tab strafe, P showcase, F1 FootIK(ON), F2 Warping(OFF), F3 LookAtIK(OFF), O/-/=/0 speed");
}

void LyraControlScript::OnFixedUpdate(Kite::Timestep ts) {
    const float dt = std::max(0.0f, ts.GetSeconds());
    if (!HasComponent<Kite::CharacterControllerComponent>() || !HasComponent<Kite::TransformComponent>()) {
        return;
    }

    auto& ccc = GetComponent<Kite::CharacterControllerComponent>();
    auto& tc = GetComponent<Kite::TransformComponent>();
    ccc.OrientRotationToMovement = false;

    if (!HasComponent<Kite::PawnControlInputComponent>()) {
        auto& created = GetEntity().AddComponent<Kite::PawnControlInputComponent>();
        created.ControlEulerDeg = { -14.0f, 0.0f, 0.0f };
    }
    auto& pawn = GetComponent<Kite::PawnControlInputComponent>();

    const bool gameplayBlocked = Kite::Input::IsGameplayInputBlocked();

    // Mode & feature toggles
    if (!gameplayBlocked && Kite::Input::IsKeyJustPressed(Kite::KeyCode::P)) {
        AutoShowcase = !AutoShowcase;
        m_ShowcaseTime = 0.0f;
        KITE_INFO("LyraControlScript: AutoShowcase = {}", AutoShowcase ? "ON" : "OFF");
    }
    if (!gameplayBlocked && Kite::Input::IsKeyJustPressed(Kite::KeyCode::Tab)) {
        StrafeMode = !StrafeMode;
        KITE_INFO("LyraControlScript: StrafeMode = {}", StrafeMode ? "ON (Lyra TPS)" : "OFF (Orient-to-Move)");
    }
    if (!gameplayBlocked && (Kite::Input::IsKeyJustPressed(Kite::KeyCode::C) || Kite::Input::IsKeyJustPressed(Kite::KeyCode::LeftControl))) {
        m_IsCrouching = !m_IsCrouching;
        KITE_INFO("LyraControlScript: Crouch = {}", m_IsCrouching ? "ON" : "OFF");
    }
    if (!gameplayBlocked && Kite::Input::IsKeyJustPressed(Kite::KeyCode::F1) && HasComponent<Kite::FootIKComponent>()) {
        m_FootIKUserEnabled = !m_FootIKUserEnabled;
        KITE_INFO("LyraControlScript: FootIK = {}", m_FootIKUserEnabled ? "ON" : "OFF");
    }
    if (HasComponent<Kite::FootIKComponent>()) {
        GetComponent<Kite::FootIKComponent>().Enabled = m_FootIKUserEnabled && ccc.IsGrounded;
    }
    if (!gameplayBlocked && Kite::Input::IsKeyJustPressed(Kite::KeyCode::F2) && HasComponent<Kite::LocomotionWarpingComponent>()) {
        auto& lw = GetComponent<Kite::LocomotionWarpingComponent>();
        lw.Enabled = !lw.Enabled;
        KITE_INFO("LyraControlScript: LocomotionWarping = {}", lw.Enabled ? "ON" : "OFF");
    }
    if (!gameplayBlocked && Kite::Input::IsKeyJustPressed(Kite::KeyCode::F3) && HasComponent<Kite::LookAtIKComponent>()) {
        auto& lk = GetComponent<Kite::LookAtIKComponent>();
        lk.Enabled = !lk.Enabled;
        KITE_INFO("LyraControlScript: LookAtIK = {}", lk.Enabled ? "ON" : "OFF");
    }

    // Playback speed controls
    if (!gameplayBlocked && Kite::Input::IsKeyJustPressed(Kite::KeyCode::O)) {
        m_AnimPaused = !m_AnimPaused;
        KITE_INFO("LyraControlScript: Animation {}", m_AnimPaused ? "PAUSED" : "RESUMED");
    }
    if (!gameplayBlocked && Kite::Input::IsKeyJustPressed(Kite::KeyCode::Minus)) {
        m_PlaybackSpeed = std::clamp(m_PlaybackSpeed - 0.15f, 0.1f, 3.0f);
        KITE_INFO("LyraControlScript: PlaybackSpeed = {:.2f}x", m_PlaybackSpeed);
    }
    if (!gameplayBlocked && Kite::Input::IsKeyJustPressed(Kite::KeyCode::Equal)) {
        m_PlaybackSpeed = std::clamp(m_PlaybackSpeed + 0.15f, 0.1f, 3.0f);
        KITE_INFO("LyraControlScript: PlaybackSpeed = {:.2f}x", m_PlaybackSpeed);
    }
    if (!gameplayBlocked && Kite::Input::IsKeyJustPressed(Kite::KeyCode::D0)) {
        m_PlaybackSpeed = 1.0f;
        KITE_INFO("LyraControlScript: PlaybackSpeed reset to 1.00x");
    }

    // Camera orbit via locked cursor (Click for Mouse Control), Right Mouse drag, or Q/E
    const bool allowMouseLook = !gameplayBlocked &&
        ((Kite::Input::GetCursorMode() == Kite::CursorMode::Locked) ||
         Kite::Input::IsMouseButtonPressed(Kite::MouseCode::ButtonRight));
    if (allowMouseLook) {
        const auto delta = Kite::Input::GetMouseDelta();
        const float signX = InvertMouseX ? -1.0f : 1.0f;
        const float signY = InvertMouseY ? -1.0f : 1.0f;
        pawn.ControlEulerDeg.y -= delta.first * MouseSensitivity * signX;
        pawn.ControlEulerDeg.x = std::clamp(pawn.ControlEulerDeg.x - delta.second * MouseSensitivity * signY, -55.0f, 25.0f);
    }
    if (!gameplayBlocked && Kite::Input::IsKeyPressed(Kite::KeyCode::Q)) {
        pawn.ControlEulerDeg.y += 90.0f * dt;
    }
    if (!gameplayBlocked && Kite::Input::IsKeyPressed(Kite::KeyCode::E)) {
        pawn.ControlEulerDeg.y -= 90.0f * dt;
    }

    // Manual movement input
    float forwardInput = 0.0f;
    float rightInput = 0.0f;
    if (!gameplayBlocked) {
        if (Kite::Input::IsKeyPressed(Kite::KeyCode::W) || Kite::Input::IsKeyPressed(Kite::KeyCode::Up)) forwardInput += 1.0f;
        if (Kite::Input::IsKeyPressed(Kite::KeyCode::S) || Kite::Input::IsKeyPressed(Kite::KeyCode::Down)) forwardInput -= 1.0f;
        if (Kite::Input::IsKeyPressed(Kite::KeyCode::D) || Kite::Input::IsKeyPressed(Kite::KeyCode::Right)) rightInput += 1.0f;
        if (Kite::Input::IsKeyPressed(Kite::KeyCode::A) || Kite::Input::IsKeyPressed(Kite::KeyCode::Left)) rightInput -= 1.0f;
    }

    const bool sprintInput = !gameplayBlocked && (Kite::Input::IsKeyPressed(Kite::KeyCode::LeftShift) || Kite::Input::IsKeyPressed(Kite::KeyCode::RightShift));
    const bool jumpPressed = !gameplayBlocked && Kite::Input::IsKeyJustPressed(Kite::KeyCode::Space);
    const bool hasManualInput = (std::abs(forwardInput) > 0.01f) || (std::abs(rightInput) > 0.01f) || jumpPressed;

    if (hasManualInput && AutoShowcase) {
        AutoShowcase = false;
    }

    // Camera view basis (Kite cameras look down -Z)
    const float yawRad = glm::radians(pawn.ControlEulerDeg.y);
    const glm::vec3 camViewForward(-std::sin(yawRad), 0.0f, -std::cos(yawRad));
    const glm::vec3 camRight(std::cos(yawRad), 0.0f, -std::sin(yawRad));

    bool activeCrouch = m_IsCrouching;
    bool activeSprint = sprintInput;
    glm::vec2 moveAxis(0.0f);

    if (!AutoShowcase) {
        moveAxis = glm::vec2(rightInput, -forwardInput);
        if (glm::length(moveAxis) > 1.0f) {
            moveAxis = glm::normalize(moveAxis);
        }
        if (jumpPressed) {
            pawn.JumpRequested = true;
            activeCrouch = false;
            m_IsCrouching = false;
        }
    } else {
        // 16-second showcase: Idle -> Walk F/B/L/R -> Jog F/B/L/R -> Crouch Walk F/R
        m_ShowcaseTime = std::fmod(m_ShowcaseTime + dt, 16.0f);
        activeCrouch = false;
        activeSprint = false;
        if (m_ShowcaseTime < 1.2f) {
            moveAxis = glm::vec2(0.0f, 0.0f);
        } else if (m_ShowcaseTime < 2.8f) {
            moveAxis = glm::vec2(0.0f, -1.0f); // Walk Fwd
        } else if (m_ShowcaseTime < 4.4f) {
            moveAxis = glm::vec2(0.0f, 1.0f);  // Walk Bwd
        } else if (m_ShowcaseTime < 6.0f) {
            moveAxis = glm::vec2(-1.0f, 0.0f); // Walk Left
        } else if (m_ShowcaseTime < 7.6f) {
            moveAxis = glm::vec2(1.0f, 0.0f);  // Walk Right
        } else if (m_ShowcaseTime < 9.2f) {
            activeSprint = true;
            moveAxis = glm::vec2(0.0f, -1.0f); // Jog Fwd
        } else if (m_ShowcaseTime < 10.8f) {
            activeSprint = true;
            moveAxis = glm::vec2(0.707f, -0.707f); // Jog Fwd-Right diagonal (BlendSpace2D!)
        } else if (m_ShowcaseTime < 12.4f) {
            activeSprint = true;
            moveAxis = glm::vec2(-0.707f, 0.707f); // Jog Bwd-Left diagonal
        } else if (m_ShowcaseTime < 14.2f) {
            activeCrouch = true;
            moveAxis = glm::vec2(0.0f, -1.0f); // Crouch Walk Fwd
        } else {
            activeCrouch = true;
            moveAxis = glm::vec2(1.0f, 0.0f);  // Crouch Walk Right
        }
    }

    pawn.MoveAxis = moveAxis;
    pawn.SprintHeld = activeSprint && !activeCrouch;

    ccc.WalkSpeed = activeCrouch ? CrouchSpeed : WalkSpeed;
    ccc.RunSpeed = activeCrouch ? CrouchSpeed : JogSpeed;

    // Compute world-space wish direction once (shared by facing and BlendSpace2D)
    const glm::vec3 wishWorld = camRight * moveAxis.x + (-camViewForward) * moveAxis.y;
    const float wishLen = glm::length(wishWorld);

    // Facing rotation: Strafe Lock faces camera forward; Orient-to-Move faces movement direction
    glm::vec3 targetFaceDir = m_DesiredFaceDir;
    if (StrafeMode) {
        targetFaceDir = camViewForward;
        if (wishLen > 0.05f) {
            const glm::vec3 wishDir = wishWorld / wishLen;
            const float wishFwd = glm::dot(wishDir, camViewForward);
            const float wishRight = glm::dot(wishDir, camRight);
            // Lyra cardinal locomotion clips have incompatible stride counts/phases and pelvis yaw
            // for 50/50 2D blending (e.g. Walk_Bwd 3 cycles vs Walk_Left 2 cycles, Walk_Fwd vs Walk_Right).
            // For all four diagonals (W+A, W+D, S+A, S+D), bank facing +/-45 deg into the travel axis
            // so the legs drive pure Fwd or pure Bwd with zero beat-frequency cancellation.
            if (std::abs(wishRight) > 0.15f) {
                if (wishFwd > 0.15f) {
                    targetFaceDir = wishDir;   // W+A / W+D: bank +/-45 deg forward, play clean Fwd
                } else if (wishFwd < -0.15f) {
                    targetFaceDir = -wishDir;  // S+A / S+D: back +/-45 deg toward travel, play clean Bwd
                }
            }
        }
    } else if (wishLen > 0.05f) {
        targetFaceDir = wishWorld / wishLen;
    }
    glm::quat targetRot = tc.Rotation;
    if (glm::length(targetFaceDir) > 1e-4f) {
        m_DesiredFaceDir = glm::normalize(targetFaceDir);
        const float targetYaw = std::atan2(m_DesiredFaceDir.x, m_DesiredFaceDir.z) + glm::radians(MeshForwardYawOffsetDeg);
        targetRot = glm::angleAxis(targetYaw, glm::vec3(0.0f, 1.0f, 0.0f));
        const float alpha = 1.0f - std::exp(-TurnSpeed * dt);
        tc.Rotation = glm::normalize(glm::slerp(tc.Rotation, targetRot, std::clamp(alpha, 0.0f, 1.0f)));
    }

    // Project movement into target character local basis (+Z forward, -X right in right-handed Y-up)
    if (HasComponent<Kite::AnimatorComponent>()) {
        auto& anim = GetComponent<Kite::AnimatorComponent>();
        anim.Playing = !m_AnimPaused;
        anim.PlaybackSpeed = m_PlaybackSpeed;

        const glm::quat targetBasisRot = glm::angleAxis(glm::radians(-MeshForwardYawOffsetDeg), glm::vec3(0.0f, 1.0f, 0.0f)) * targetRot;
        const glm::vec3 charForward = targetBasisRot * glm::vec3(0.0f, 0.0f, 1.0f);
        const glm::vec3 charRight = targetBasisRot * glm::vec3(-1.0f, 0.0f, 0.0f);
        const glm::vec3 horizVel(ccc.Velocity.x, 0.0f, ccc.Velocity.z);

        const float targetSpeed = activeCrouch ? CrouchSpeed : (pawn.SprintHeld ? JogSpeed : WalkSpeed);
        const float minBlendRadius = activeCrouch ? CrouchSpeed : WalkSpeed;
        const float maxBlendRadius = activeCrouch ? CrouchSpeed : JogSpeed;
        const glm::vec3 animVel = (wishLen > 0.05f) ? (wishWorld * targetSpeed) : horizVel;

        const bool isMoving = (wishLen > 0.05f);
        const float horizSpeed = glm::length(horizVel);
        m_PivotTimer = std::max(0.0f, m_PivotTimer - dt);
        m_PivotCooldown = std::max(0.0f, m_PivotCooldown - dt);
        if (isMoving && !activeCrouch && ccc.IsGrounded && horizSpeed > 1.8f && m_PivotCooldown <= 0.0f) {
            const glm::vec3 wishDir = wishWorld / wishLen;
            const glm::vec3 velDir = horizVel / horizSpeed;
            if (glm::dot(wishDir, velDir) < -0.5f) {
                m_PivotTimer = 0.16f;
                m_PivotCooldown = 0.45f;
            }
        }

        glm::vec2 blendParam(glm::dot(animVel, charRight), glm::dot(animVel, charForward));
        const float len = glm::length(blendParam);
        if (isMoving && len > 0.05f) {
            const float desiredSpeed = std::clamp(len, minBlendRadius, maxBlendRadius);
            const float l1Norm = std::abs(blendParam.x) + std::abs(blendParam.y);
            if (l1Norm > 1e-5f) {
                blendParam *= (desiredSpeed / l1Norm);
            }
            m_LastBlendParam = blendParam;
            m_StopBlendParam = blendParam;
        } else {
            blendParam = activeCrouch ? glm::vec2(0.0f, 0.0f) : m_StopBlendParam;
        }

        float moveDistDelta = 0.0f;
        if (m_HasPrevPosition && isMoving) {
            const float dx = tc.Translation.x - m_PrevPosition.x;
            const float dz = tc.Translation.z - m_PrevPosition.z;
            const float d = std::hypot(dx, dz);
            moveDistDelta = (d <= 2.0f) ? d : 0.0f;
        }
        if (!m_WasMoving && isMoving && ccc.IsGrounded) {
            const float vNext = std::min(targetSpeed, horizSpeed + ccc.Settings.GroundAcceleration * dt);
            const float predictedDist = 0.5f * (horizSpeed + vNext) * dt;
            moveDistDelta = std::max(moveDistDelta, predictedDist);
        }
        m_PrevPosition = tc.Translation;
        m_HasPrevPosition = true;
        m_WasMoving = isMoving;

        float stopDist = 0.0f;
        if (!isMoving && ccc.IsGrounded) {
            const float vPost = std::max(0.0f, horizSpeed - ccc.Settings.GroundDeceleration * dt);
            stopDist = Kite::DistanceMatching::ComputeStoppingDistance(vPost, ccc.Settings.GroundDeceleration);
        }

        float pivotDist = 0.0f;
        if (isMoving && ccc.IsGrounded && horizSpeed > 0.1f && wishLen > 0.05f) {
            const glm::vec3 wishDir = wishWorld / wishLen;
            const float vAgainst = -glm::dot(horizVel, wishDir);
            if (vAgainst > 0.05f) {
                const float vAfter = std::max(0.0f, vAgainst - ccc.Settings.GroundAcceleration * dt);
                pivotDist = Kite::DistanceMatching::ComputeStoppingDistance(vAfter, ccc.Settings.GroundAcceleration);
            }
        }

        anim.SetFloat("StrafeSpeed", blendParam.x);
        anim.SetFloat("ForwardSpeed", blendParam.y);
        anim.SetFloat("StopStrafeSpeed", m_StopBlendParam.x);
        anim.SetFloat("StopForwardSpeed", m_StopBlendParam.y);
        anim.SetFloat("StopDistance", stopDist);
        anim.SetFloat("PivotDistance", pivotDist);
        anim.SetFloat("MoveDistanceDelta", moveDistDelta);
        anim.SetFloat("Speed", horizSpeed);
        anim.SetBool("IsMoving", isMoving);
        anim.SetBool("IsPivoting", m_PivotTimer > 0.0f);
        anim.SetBool("IsCrouching", activeCrouch);
    }
}

KITE_REGISTER_SCRIPT(LyraControlScript)
