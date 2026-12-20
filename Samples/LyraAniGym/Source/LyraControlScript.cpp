#include "LyraControlScript.hpp"

#include <Kite/Components.hpp>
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
    reg.AddField("MeshForwardYawOffsetDeg", &LyraControlScript::MeshForwardYawOffsetDeg, -180.0f, 180.0f, "Extra yaw offset for skeletal rest pose forward axis");
}

void LyraControlScript::OnCreate() {
    m_IsCrouching = false;
    m_AnimPaused = false;
    m_PlaybackSpeed = 1.0f;
    m_ShowcaseTime = 0.0f;
    m_DesiredFaceDir = glm::vec3(0.0f, 0.0f, -1.0f);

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
        anim.SetBool("IsCrouching", false);
    }

    KITE_INFO("LyraControlScript ready: WASD move, Shift jog, C crouch, Space jump, RMB/Q/E camera, Tab strafe, P showcase, F1 FootIK, F2 Warping, F3 LookAtIK, O/-/=/0 speed");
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

    // Mode & feature toggles
    if (Kite::Input::IsKeyJustPressed(Kite::KeyCode::P)) {
        AutoShowcase = !AutoShowcase;
        m_ShowcaseTime = 0.0f;
        KITE_INFO("LyraControlScript: AutoShowcase = {}", AutoShowcase ? "ON" : "OFF");
    }
    if (Kite::Input::IsKeyJustPressed(Kite::KeyCode::Tab)) {
        StrafeMode = !StrafeMode;
        KITE_INFO("LyraControlScript: StrafeMode = {}", StrafeMode ? "ON (Lyra TPS)" : "OFF (Orient-to-Move)");
    }
    if (Kite::Input::IsKeyJustPressed(Kite::KeyCode::C) || Kite::Input::IsKeyJustPressed(Kite::KeyCode::LeftControl)) {
        m_IsCrouching = !m_IsCrouching;
        KITE_INFO("LyraControlScript: Crouch = {}", m_IsCrouching ? "ON" : "OFF");
    }
    if (Kite::Input::IsKeyJustPressed(Kite::KeyCode::F1) && HasComponent<Kite::FootIKComponent>()) {
        auto& ik = GetComponent<Kite::FootIKComponent>();
        ik.Enabled = !ik.Enabled;
        KITE_INFO("LyraControlScript: FootIK = {}", ik.Enabled ? "ON" : "OFF");
    }
    if (Kite::Input::IsKeyJustPressed(Kite::KeyCode::F2) && HasComponent<Kite::LocomotionWarpingComponent>()) {
        auto& lw = GetComponent<Kite::LocomotionWarpingComponent>();
        lw.Enabled = !lw.Enabled;
        KITE_INFO("LyraControlScript: LocomotionWarping = {}", lw.Enabled ? "ON" : "OFF");
    }
    if (Kite::Input::IsKeyJustPressed(Kite::KeyCode::F3) && HasComponent<Kite::LookAtIKComponent>()) {
        auto& lk = GetComponent<Kite::LookAtIKComponent>();
        lk.Enabled = !lk.Enabled;
        KITE_INFO("LyraControlScript: LookAtIK = {}", lk.Enabled ? "ON" : "OFF");
    }

    // Playback speed controls
    if (Kite::Input::IsKeyJustPressed(Kite::KeyCode::O)) {
        m_AnimPaused = !m_AnimPaused;
        KITE_INFO("LyraControlScript: Animation {}", m_AnimPaused ? "PAUSED" : "RESUMED");
    }
    if (Kite::Input::IsKeyJustPressed(Kite::KeyCode::Minus)) {
        m_PlaybackSpeed = std::clamp(m_PlaybackSpeed - 0.15f, 0.1f, 3.0f);
        KITE_INFO("LyraControlScript: PlaybackSpeed = {:.2f}x", m_PlaybackSpeed);
    }
    if (Kite::Input::IsKeyJustPressed(Kite::KeyCode::Equal)) {
        m_PlaybackSpeed = std::clamp(m_PlaybackSpeed + 0.15f, 0.1f, 3.0f);
        KITE_INFO("LyraControlScript: PlaybackSpeed = {:.2f}x", m_PlaybackSpeed);
    }
    if (Kite::Input::IsKeyJustPressed(Kite::KeyCode::D0)) {
        m_PlaybackSpeed = 1.0f;
        KITE_INFO("LyraControlScript: PlaybackSpeed reset to 1.00x");
    }

    // Camera orbit via Right Mouse drag or Q/E
    if (Kite::Input::IsMouseButtonPressed(Kite::MouseCode::ButtonRight)) {
        const auto delta = Kite::Input::GetMouseDelta();
        pawn.ControlEulerDeg.y -= delta.first * MouseSensitivity;
        pawn.ControlEulerDeg.x = std::clamp(pawn.ControlEulerDeg.x - delta.second * MouseSensitivity, -55.0f, 25.0f);
    }
    if (Kite::Input::IsKeyPressed(Kite::KeyCode::Q)) {
        pawn.ControlEulerDeg.y += 90.0f * dt;
    }
    if (Kite::Input::IsKeyPressed(Kite::KeyCode::E)) {
        pawn.ControlEulerDeg.y -= 90.0f * dt;
    }

    // Manual movement input
    float forwardInput = 0.0f;
    float rightInput = 0.0f;
    if (Kite::Input::IsKeyPressed(Kite::KeyCode::W) || Kite::Input::IsKeyPressed(Kite::KeyCode::Up)) forwardInput += 1.0f;
    if (Kite::Input::IsKeyPressed(Kite::KeyCode::S) || Kite::Input::IsKeyPressed(Kite::KeyCode::Down)) forwardInput -= 1.0f;
    if (Kite::Input::IsKeyPressed(Kite::KeyCode::D) || Kite::Input::IsKeyPressed(Kite::KeyCode::Right)) rightInput += 1.0f;
    if (Kite::Input::IsKeyPressed(Kite::KeyCode::A) || Kite::Input::IsKeyPressed(Kite::KeyCode::Left)) rightInput -= 1.0f;

    const bool sprintInput = Kite::Input::IsKeyPressed(Kite::KeyCode::LeftShift) || Kite::Input::IsKeyPressed(Kite::KeyCode::RightShift);
    const bool jumpPressed = Kite::Input::IsKeyJustPressed(Kite::KeyCode::Space);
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

    // Facing rotation: Strafe Lock faces camera forward; Orient-to-Move faces movement direction
    glm::vec3 targetFaceDir = m_DesiredFaceDir;
    if (StrafeMode) {
        targetFaceDir = camViewForward;
    } else {
        const glm::vec3 wishWorld = camRight * moveAxis.x + (-camViewForward) * moveAxis.y;
        if (glm::length(wishWorld) > 0.05f) {
            targetFaceDir = glm::normalize(wishWorld);
        }
    }
    if (glm::length(targetFaceDir) > 1e-4f) {
        m_DesiredFaceDir = glm::normalize(targetFaceDir);
        const float targetYaw = std::atan2(m_DesiredFaceDir.x, m_DesiredFaceDir.z) + glm::radians(MeshForwardYawOffsetDeg);
        const glm::quat targetRot = glm::angleAxis(targetYaw, glm::vec3(0.0f, 1.0f, 0.0f));
        const float alpha = 1.0f - std::exp(-TurnSpeed * dt);
        tc.Rotation = glm::normalize(glm::slerp(tc.Rotation, targetRot, std::clamp(alpha, 0.0f, 1.0f)));
    }

    // Project horizontal velocity into character local basis (+Z forward, -X right in right-handed Y-up)
    if (HasComponent<Kite::AnimatorComponent>()) {
        auto& anim = GetComponent<Kite::AnimatorComponent>();
        anim.Playing = !m_AnimPaused;
        anim.PlaybackSpeed = m_PlaybackSpeed;

        const glm::quat basisRot = glm::angleAxis(glm::radians(-MeshForwardYawOffsetDeg), glm::vec3(0.0f, 1.0f, 0.0f)) * tc.Rotation;
        const glm::vec3 charForward = basisRot * glm::vec3(0.0f, 0.0f, 1.0f);
        const glm::vec3 charRight = basisRot * glm::vec3(-1.0f, 0.0f, 0.0f);
        const glm::vec3 horizVel(ccc.Velocity.x, 0.0f, ccc.Velocity.z);

        const float forwardSpeed = glm::dot(horizVel, charForward);
        const float strafeSpeed = glm::dot(horizVel, charRight);

        anim.SetFloat("ForwardSpeed", forwardSpeed);
        anim.SetFloat("StrafeSpeed", strafeSpeed);
        anim.SetFloat("Speed", glm::length(horizVel));
        anim.SetBool("IsCrouching", activeCrouch);
    }
}

KITE_REGISTER_SCRIPT(LyraControlScript)
