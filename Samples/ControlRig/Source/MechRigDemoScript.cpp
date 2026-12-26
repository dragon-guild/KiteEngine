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

#include "MechRigDemoScript.hpp"

#include <Kite/Components.hpp>
#include <Kite/Input.hpp>
#include <Kite/KeyCodes.hpp>
#include <Kite/Log.hpp>
#include <Kite/PhysicsScene.hpp>
#include <Kite/Scene.hpp>

#include <algorithm>
#include <cmath>

namespace {
    constexpr float kPi = 3.14159265359f;
    constexpr float kTwoPi = 6.28318530718f;
    constexpr float kFloorClampXZ = 25.5f;

    // Matches Mech_Skeleton.kiteasset bind positions produced by Samples/ControlRig/Tools/generate_mech_rig.py
    constexpr glm::vec3 kCannonCtrlBindOffset{ -0.0083f, 5.1395f, 4.4614f };
    constexpr glm::vec3 kMainGunBindPos{ 0.0f, 3.2642f, -0.1735f };

    constexpr std::array<glm::vec3, 4> kBindAnklePos = {{
        {  2.7178f, 0.4553f,  4.4928f }, // 0: leg_fr_04_l
        { -2.7178f, 0.4553f,  4.4928f }, // 1: leg_fr_04_r
        {  3.2613f, 0.4553f, -3.7199f }, // 2: leg_bk_04_l
        { -3.2613f, 0.4553f, -3.7199f }  // 3: leg_bk_04_r
    }};

    constexpr std::array<const char*, 4> kLegCtrlNames = {{
        "leg_fr_04_l_ctrl",
        "leg_fr_04_r_ctrl",
        "leg_bk_04_l_ctrl",
        "leg_bk_04_r_ctrl"
    }};

    constexpr std::array<const char*, 4> kLegPvNames = {{
        "leg_fr_04_l_pv",
        "leg_fr_04_r_pv",
        "leg_bk_04_l_pv",
        "leg_bk_04_r_pv"
    }};

    float WrapAngleRad(float a) {
        while (a > kPi) a -= kTwoPi;
        while (a < -kPi) a += kTwoPi;
        return a;
    }

    float SmoothStep01(float edge0, float edge1, float x) {
        const float denom = std::max(1e-5f, edge1 - edge0);
        const float t = std::clamp((x - edge0) / denom, 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    }

    float ExtractYawFromQuat(const glm::quat& q) {
        const glm::vec3 fwd = glm::normalize(q * glm::vec3(0.0f, 0.0f, 1.0f));
        if (std::abs(fwd.x) < 1e-5f && std::abs(fwd.z) < 1e-5f) {
            return 0.0f;
        }
        return std::atan2(fwd.x, fwd.z);
    }

    glm::vec2 SafeNormXZ(const glm::vec2& v, const glm::vec2& fallback) {
        const float lenSq = glm::dot(v, v);
        if (!std::isfinite(lenSq) || lenSq < 1e-8f) {
            return fallback;
        }
        return v / std::sqrt(lenSq);
    }
} // namespace

void MechRigDemoScript::RegisterFields(Kite::ScriptFieldRegistry& reg) {
    reg.AddField("AutoDemo", &MechRigDemoScript::AutoDemo, "Live showcase animation (toggle: P)");
    reg.AddField("TrackTargetMarker", &MechRigDemoScript::TrackTargetMarker, "Track TargetMarker_Aim entity instead of player crosshair (toggle: T)");
    reg.AddField("FollowCamera", &MechRigDemoScript::FollowCamera, "Drive MainCamera as 3rd-person orbit camera in playable mode");
    reg.AddField("BarrelAvoidance", &MechRigDemoScript::BarrelAvoidance, "Auto-duck legs and guard barrel depression when aiming low over a leg");
    reg.AddField("MoveSpeed", &MechRigDemoScript::MoveSpeed, 0.5f, 10.0f, "Walk speed (m/s)");
    reg.AddField("SprintSpeed", &MechRigDemoScript::SprintSpeed, 1.0f, 14.0f, "Sprint speed while holding Shift (m/s)");
    reg.AddField("TurnSpeedDeg", &MechRigDemoScript::TurnSpeedDeg, 15.0f, 180.0f, "Chassis yaw turn rate (deg/s)");
    reg.AddField("StepTriggerDistance", &MechRigDemoScript::StepTriggerDistance, 0.4f, 2.2f, "Distance from ideal foothold before stepping (m)");
    reg.AddField("StepDuration", &MechRigDemoScript::StepDuration, 0.12f, 0.6f, "Duration of one diagonal step swing (s)");
    reg.AddField("CrouchDepth", &MechRigDemoScript::CrouchDepth, 0.1f, 1.2f, "Body lower offset when crouching (C toggle, m)");
    reg.AddField("MouseSensitivity", &MechRigDemoScript::MouseSensitivity, 0.0005f, 0.015f, "Camera/turret mouse sensitivity (rad/px)");
    reg.AddField("CameraDistance", &MechRigDemoScript::CameraDistance, 8.5f, 26.0f, "Default 3rd-person camera distance (m)");
    reg.AddField("BodySwayAmplitude", &MechRigDemoScript::BodySwayAmplitude, 0.0f, 1.2f, "Auto demo vertical crouch/heave amplitude (m)");
    reg.AddField("StepHeight", &MechRigDemoScript::StepHeight, 0.0f, 1.5f, "Diagonal spider-gait foot lift height (m)");
    reg.AddField("RecoilKickCm", &MechRigDemoScript::RecoilKickCm, 0.0f, 120.0f, "Main gun recoil kick along bore (cm, Space/LMB to fire)");
}

void MechRigDemoScript::OnCreate() {
    m_Time = 0.0f;
    m_RecoilOffsetCm = 0.0f;
    m_RecoilImpulse = 0.0f;
    m_RecoilTimer = 0.0f;
    m_VelXZ = glm::vec2(0.0f);
    m_Crouching = false;
    m_CrouchBlend = 0.0f;
    m_WalkBobPhase = 0.0f;
    m_LandingBump = 0.0f;
    m_TerrainPitch = 0.0f;
    m_TerrainRoll = 0.0f;
    m_GroundYInitialized = false;
    m_CamInitialized = false;
    m_CamDist = std::clamp(CameraDistance, 8.5f, 26.0f);

    if (HasComponent<Kite::TransformComponent>()) {
        const auto& tc = GetComponent<Kite::TransformComponent>();
        m_SpawnPos = tc.Translation;
        m_SpawnRot = glm::normalize(tc.Rotation);
        m_ChassisYawRad = ExtractYawFromQuat(m_SpawnRot);
    } else {
        m_SpawnPos = glm::vec3(0.0f, 0.300651f, 0.0f);
        m_SpawnRot = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        m_ChassisYawRad = 0.0f;
    }

    m_CamYawRad = m_ChassisYawRad;
    m_CamPitchRad = -0.22f;
    m_CurrentGunDirXZ = glm::vec3(std::sin(m_ChassisYawRad), 0.0f, std::cos(m_ChassisYawRad));
    m_RecoilDirXZ = glm::vec2(m_CurrentGunDirXZ.x, m_CurrentGunDirXZ.z);
    m_AimWorldPos = m_SpawnPos + m_CurrentGunDirXZ * 18.0f + glm::vec3(0.0f, 4.0f, 0.0f);

    ResetGaitState();

    m_PrevAutoDemo = AutoDemo;
    m_PrevP = false;
    m_PrevR = false;
    m_PrevT = false;
    m_PrevC = false;
    m_PrevSpace = false;
    m_PrevLMB = false;

    KITE_INFO("MechRigDemo: Playable Mode ready. WASD: Move | Shift: Sprint | Q/E: Turn | Mouse/Arrows: Aim & Camera | Scroll: Zoom | Space/LMB: Fire | C: Crouch | T: Aim Mode | P: Auto Demo | R: Reset");
}

Kite::Entity MechRigDemoScript::FindEntityByTag(const char* tag) const {
    auto* sceneData = GetEntity().GetSceneData();
    if (!sceneData || !tag) {
        return {};
    }
    auto& registry = sceneData->GetRegistry();
    for (auto ent : registry.view<Kite::TagComponent>()) {
        if (registry.get<Kite::TagComponent>(ent).Tag == tag) {
            return Kite::Entity(ent, sceneData);
        }
    }
    return {};
}

bool MechRigDemoScript::SampleGround(const glm::vec2& worldXZ,
                                     float refY,
                                     glm::vec3& outHitPos,
                                     glm::vec3& outHitNorm) const {
    auto* sceneData = GetEntity().GetSceneData();
    Kite::PhysicsScene* physScene = (sceneData && sceneData->GetRuntimeScene())
        ? sceneData->GetRuntimeScene()->GetPhysicsScene()
        : nullptr;
    if (physScene) {
        Kite::PhysicsQueryFilter filter;
        filter.TriggerMode = Kite::QueryTriggerMode::Ignore;
        Kite::RayCastHit hit{};
        const glm::vec3 origin(worldXZ.x, refY + 3.5f, worldXZ.y);
        if (physScene->CastRay(origin, glm::vec3(0.0f, -1.0f, 0.0f), 9.0f, hit, filter)) {
            outHitPos = hit.Position;
            const float nLen = glm::length(hit.Normal);
            outHitNorm = (std::isfinite(nLen) && nLen > 1e-4f)
                ? (hit.Normal / nLen)
                : glm::vec3(0.0f, 1.0f, 0.0f);
            return true;
        }
    }

    outHitPos = glm::vec3(worldXZ.x, 0.0f, worldXZ.y);
    outHitNorm = glm::vec3(0.0f, 1.0f, 0.0f);
    return false;
}

void MechRigDemoScript::ResetGaitState() {
    for (auto& leg : m_Legs) {
        leg = LegGaitState{};
    }
    m_LastSteppedPair = 1;
}

void MechRigDemoScript::TriggerRecoil(const glm::vec3& gunDirXZ) {
    m_RecoilOffsetCm = std::max(0.0f, RecoilKickCm);
    m_RecoilImpulse = 1.0f;
    m_RecoilDirXZ = SafeNormXZ(glm::vec2(gunDirXZ.x, gunDirXZ.z), glm::vec2(0.0f, 1.0f));
}

void MechRigDemoScript::OnUpdate(Kite::Timestep ts) {
    const float dt = std::clamp(ts.GetSeconds(), 0.0f, 0.05f);
    UpdateCameraAndAim(dt);
}

void MechRigDemoScript::UpdateCameraAndAim(float dt) {
    const bool blocked = Kite::Input::IsGameplayInputBlocked();

    if (!blocked) {
        const bool mouseLookActive =
            (Kite::Input::GetCursorMode() == Kite::CursorMode::Locked) ||
            Kite::Input::IsMouseButtonPressed(Kite::MouseCode::ButtonRight);
        if (mouseLookActive) {
            const auto delta = Kite::Input::GetMouseDelta();
            m_CamYawRad = WrapAngleRad(m_CamYawRad - delta.first * MouseSensitivity);
            m_CamPitchRad = std::clamp(m_CamPitchRad - delta.second * MouseSensitivity, -0.58f, 0.42f);
        }

        const float arrowRate = 1.7f * dt;
        if (Kite::Input::IsKeyPressed(Kite::KeyCode::Left))  m_CamYawRad = WrapAngleRad(m_CamYawRad + arrowRate);
        if (Kite::Input::IsKeyPressed(Kite::KeyCode::Right)) m_CamYawRad = WrapAngleRad(m_CamYawRad - arrowRate);
        if (Kite::Input::IsKeyPressed(Kite::KeyCode::Up))    m_CamPitchRad = std::clamp(m_CamPitchRad + arrowRate * 0.7f, -0.58f, 0.42f);
        if (Kite::Input::IsKeyPressed(Kite::KeyCode::Down))  m_CamPitchRad = std::clamp(m_CamPitchRad - arrowRate * 0.7f, -0.58f, 0.42f);

        const float scrollY = Kite::Input::GetMouseScrollY();
        if (std::abs(scrollY) > 1e-4f) {
            m_CamDist = std::clamp(m_CamDist - scrollY * 1.2f, 8.5f, 26.0f);
        }
    }

    if (!HasComponent<Kite::TransformComponent>()) {
        return;
    }

    const glm::vec3 mechPos = GetComponent<Kite::TransformComponent>().Translation;
    const float cosPitch = std::cos(m_CamPitchRad);
    const glm::vec3 camFwd = glm::normalize(glm::vec3(
        std::sin(m_CamYawRad) * cosPitch,
        std::sin(m_CamPitchRad),
        std::cos(m_CamYawRad) * cosPitch));
    const glm::vec3 pivot = mechPos + glm::vec3(0.0f, 3.6f, 0.0f);
    glm::vec3 desiredCamPos = pivot - camFwd * m_CamDist;

    glm::vec3 camGroundHit(0.0f);
    glm::vec3 camGroundNorm(0.0f, 1.0f, 0.0f);
    if (SampleGround(glm::vec2(desiredCamPos.x, desiredCamPos.z), mechPos.y, camGroundHit, camGroundNorm)) {
        desiredCamPos.y = std::max(desiredCamPos.y, camGroundHit.y + 0.8f);
    } else {
        desiredCamPos.y = std::max(desiredCamPos.y, 0.8f);
    }

    if (!m_CamInitialized || dt <= 1e-6f) {
        m_SmoothedCamPos = desiredCamPos;
        m_CamInitialized = true;
    } else {
        const float camAlpha = 1.0f - std::exp(-14.0f * dt);
        m_SmoothedCamPos = glm::mix(m_SmoothedCamPos, desiredCamPos, camAlpha);
    }

    if (FollowCamera && !AutoDemo) {
        Kite::Entity camEnt = FindEntityByTag("MainCamera");
        if (camEnt && camEnt.HasComponent<Kite::TransformComponent>()) {
            auto& camTc = camEnt.GetComponent<Kite::TransformComponent>();
            const glm::vec3 lookTarget = pivot + camFwd * 12.0f;
            const glm::vec3 viewDir = glm::normalize(lookTarget - m_SmoothedCamPos);
            camTc.Translation = m_SmoothedCamPos;
            camTc.Rotation = glm::normalize(glm::quatLookAt(viewDir, glm::vec3(0.0f, 1.0f, 0.0f)));
        }
    }

    // Crosshair world aim raycast from camera forward past the Mech.
    auto* sceneData = GetEntity().GetSceneData();
    Kite::PhysicsScene* physScene = (sceneData && sceneData->GetRuntimeScene())
        ? sceneData->GetRuntimeScene()->GetPhysicsScene()
        : nullptr;
    const glm::vec3 rayOrigin = m_SmoothedCamPos + camFwd * 4.0f;
    bool hitAim = false;
    if (physScene) {
        Kite::PhysicsQueryFilter filter;
        filter.TriggerMode = Kite::QueryTriggerMode::Ignore;
        Kite::RayCastHit hit{};
        if (physScene->CastRay(rayOrigin, camFwd, 85.0f, hit, filter)) {
            m_AimWorldPos = hit.Position;
            hitAim = true;
        }
    }
    if (!hitAim) {
        m_AimWorldPos = pivot + camFwd * 28.0f;
    }
}

void MechRigDemoScript::OnFixedUpdate(Kite::Timestep ts) {
    const float dt = std::clamp(ts.GetSeconds(), 0.0f, 0.05f);
    const bool blocked = Kite::Input::IsGameplayInputBlocked();

    const bool pDown = !blocked && Kite::Input::IsKeyPressed(Kite::KeyCode::P);
    if (pDown && !m_PrevP) {
        AutoDemo = !AutoDemo;
        ResetAllRigControls();
        ResetGaitState();
        m_VelXZ = glm::vec2(0.0f);
        m_RecoilOffsetCm = 0.0f;
        m_RecoilImpulse = 0.0f;
        if (AutoDemo) {
            KITE_INFO("MechRigDemo: Auto Showcase enabled (P: return to Playable Mode, Space: fire, R: reset).");
        } else {
            KITE_INFO("MechRigDemo: Playable Mode enabled (WASD: Move, Shift: Sprint, Q/E: Turn, Mouse/Arrows: Aim, Space/LMB: Fire, C: Crouch, T: Aim Mode).");
        }
    }
    m_PrevP = pDown;

    const bool tDown = !blocked && Kite::Input::IsKeyPressed(Kite::KeyCode::T);
    if (tDown && !m_PrevT) {
        TrackTargetMarker = !TrackTargetMarker;
        KITE_INFO(TrackTargetMarker
            ? "MechRigDemo: Aim Mode -> Tracking TargetMarker_Aim (press T for Player Crosshair)."
            : "MechRigDemo: Aim Mode -> Player Crosshair (press T for TargetMarker_Aim).");
    }
    m_PrevT = tDown;

    const bool cDown = !blocked && Kite::Input::IsKeyPressed(Kite::KeyCode::C);
    if (cDown && !m_PrevC) {
        m_Crouching = !m_Crouching;
    }
    m_PrevC = cDown;

    const bool rDown = !blocked && Kite::Input::IsKeyPressed(Kite::KeyCode::R);
    if (rDown && !m_PrevR) {
        if (HasComponent<Kite::TransformComponent>()) {
            auto& tc = GetComponent<Kite::TransformComponent>();
            tc.Translation = m_SpawnPos;
            tc.Rotation = m_SpawnRot;
            m_ChassisYawRad = ExtractYawFromQuat(m_SpawnRot);
            m_CamYawRad = m_ChassisYawRad;
            m_CamPitchRad = -0.22f;
        }
        m_VelXZ = glm::vec2(0.0f);
        m_Crouching = false;
        m_CrouchBlend = 0.0f;
        m_TerrainPitch = 0.0f;
        m_TerrainRoll = 0.0f;
        m_LandingBump = 0.0f;
        m_GroundYInitialized = false;
        m_CamInitialized = false;
        m_RecoilOffsetCm = 0.0f;
        m_RecoilImpulse = 0.0f;
        ResetAllRigControls();
        ResetGaitState();
    }
    m_PrevR = rDown;

    const bool spaceDown = !blocked && Kite::Input::IsKeyPressed(Kite::KeyCode::Space);
    const bool lmbLockedDown = !blocked &&
        (Kite::Input::GetCursorMode() == Kite::CursorMode::Locked) &&
        Kite::Input::IsMouseButtonPressed(Kite::MouseCode::ButtonLeft);
    if ((spaceDown && !m_PrevSpace) || (lmbLockedDown && !m_PrevLMB)) {
        TriggerRecoil(m_CurrentGunDirXZ);
    }
    m_PrevSpace = spaceDown;
    m_PrevLMB = lmbLockedDown;

    if (m_PrevAutoDemo != AutoDemo) {
        ResetAllRigControls();
        ResetGaitState();
        m_VelXZ = glm::vec2(0.0f);
        m_PrevAutoDemo = AutoDemo;
    }

    const glm::quat kIdentity(1.0f, 0.0f, 0.0f, 0.0f);

    // Smooth exponential return for main-gun barrel recoil kick (both modes).
    if (m_RecoilOffsetCm > 0.05f) {
        SetRigControlTransform("cannon_01_ctrl", glm::vec3(0.0f, m_RecoilOffsetCm, 0.0f), kIdentity);
        m_RecoilOffsetCm *= std::exp(-9.0f * dt);
        if (m_RecoilOffsetCm <= 0.05f) {
            m_RecoilOffsetCm = 0.0f;
            SetRigControlTransform("cannon_01_ctrl", glm::vec3(0.0f), kIdentity);
        }
    }
    if (m_RecoilImpulse > 0.001f) {
        m_RecoilImpulse *= std::exp(-8.5f * dt);
        if (m_RecoilImpulse <= 0.001f) {
            m_RecoilImpulse = 0.0f;
        }
    }

    if (AutoDemo) {
        UpdateAutoDemo(dt);
    } else {
        UpdatePlayableMech(dt);
    }
}

void MechRigDemoScript::UpdateAutoDemo(float dt) {
    const glm::quat kIdentity(1.0f, 0.0f, 0.0f, 0.0f);
    SetRigControlBool("enable_scene_target", TrackTargetMarker);

    m_Time += dt;
    m_RecoilTimer += dt;
    if (m_RecoilTimer >= 3.2f) {
        m_RecoilTimer = 0.0f;
        TriggerRecoil(m_CurrentGunDirXZ);
    }

    // 1. Body heave/crouch + subtle pitch/roll to flex all 22 hydraulic pistons & 19 jiggle cords
    const float heaveY = (std::sin(m_Time * 1.4f) * 0.5f - 0.5f) * BodySwayAmplitude;
    const float swayX = std::sin(m_Time * 0.7f) * 0.25f;
    const float swayZ = std::cos(m_Time * 0.9f) * 0.20f;
    const float pitchRad = std::sin(m_Time * 1.1f) * glm::radians(4.5f);
    const float rollRad = std::cos(m_Time * 0.8f) * glm::radians(4.0f);
    const glm::quat baseRot = glm::normalize(
        glm::angleAxis(rollRad, glm::vec3(0.0f, 0.0f, 1.0f)) *
        glm::angleAxis(pitchRad, glm::vec3(1.0f, 0.0f, 0.0f)));
    SetRigControlTransform("base_ctrl", glm::vec3(swayX, heaveY, swayZ), baseRot);

    // 2. Turret & main gun tracking TargetMarker_Aim
    if (HasComponent<Kite::TransformComponent>()) {
        const auto targetEnt = FindEntityByTag("TargetMarker_Aim");
        if (targetEnt && targetEnt.HasComponent<Kite::TransformComponent>()) {
            const auto& mechTc = GetComponent<Kite::TransformComponent>();
            const auto& tgtTc = targetEnt.GetComponent<Kite::TransformComponent>();
            const glm::vec3 localTarget = glm::inverse(glm::normalize(mechTc.Rotation)) *
                (tgtTc.Translation - mechTc.Translation);
            SetRigControlTransform("cannon_ctrl", localTarget - kCannonCtrlBindOffset, kIdentity);
        }
    }

    // 3. Alternating diagonal spider-gait stepping
    const float phaseA = std::fmod(m_Time * 1.6f, kTwoPi);
    const float phaseB = std::fmod(phaseA + kPi, kTwoPi);
    auto evalStep = [&](float phase) -> glm::vec3 {
        const float lift = std::max(0.0f, std::sin(phase));
        const float liftSmooth = lift * lift;
        const float stride = std::cos(phase) * 0.35f;
        return glm::vec3(0.0f, liftSmooth * StepHeight, stride);
    };
    const glm::vec3 stepA = evalStep(phaseA);
    const glm::vec3 stepB = evalStep(phaseB);
    SetRigControlTransform(kLegCtrlNames[0], stepA, kIdentity);
    SetRigControlTransform(kLegCtrlNames[3], stepA, kIdentity);
    SetRigControlTransform(kLegCtrlNames[1], stepB, kIdentity);
    SetRigControlTransform(kLegCtrlNames[2], stepB, kIdentity);
}

void MechRigDemoScript::UpdatePlayableMech(float dt) {
    if (!HasComponent<Kite::TransformComponent>()) {
        return;
    }

    const glm::quat kIdentity(1.0f, 0.0f, 0.0f, 0.0f);
    const bool blocked = Kite::Input::IsGameplayInputBlocked();
    auto& tc = GetComponent<Kite::TransformComponent>();

    // Ensure Control Rig yields turret to player aim when TrackTargetMarker is off.
    SetRigControlBool("enable_scene_target", TrackTargetMarker);

    // 1. Movement & Steering (WASD camera-relative, Shift sprint, Q/E manual chassis turn)
    const glm::vec2 camFwdXZ = SafeNormXZ(
        glm::vec2(std::sin(m_CamYawRad), std::cos(m_CamYawRad)),
        glm::vec2(0.0f, 1.0f));
    const glm::vec2 camRightXZ(-camFwdXZ.y, camFwdXZ.x);

    glm::vec2 moveInput(0.0f);
    bool sprinting = false;
    float manualTurn = 0.0f;
    if (!blocked) {
        if (Kite::Input::IsKeyPressed(Kite::KeyCode::W)) moveInput += camFwdXZ;
        if (Kite::Input::IsKeyPressed(Kite::KeyCode::S)) moveInput -= camFwdXZ;
        if (Kite::Input::IsKeyPressed(Kite::KeyCode::D)) moveInput += camRightXZ;
        if (Kite::Input::IsKeyPressed(Kite::KeyCode::A)) moveInput -= camRightXZ;
        sprinting = Kite::Input::IsKeyPressed(Kite::KeyCode::LeftShift) ||
                    Kite::Input::IsKeyPressed(Kite::KeyCode::RightShift);
        if (Kite::Input::IsKeyPressed(Kite::KeyCode::Q)) manualTurn += 1.0f;
        if (Kite::Input::IsKeyPressed(Kite::KeyCode::E)) manualTurn -= 1.0f;
    }

    const float inputLen = glm::length(moveInput);
    const float maxTurnRad = glm::radians(std::max(10.0f, TurnSpeedDeg)) * dt;
    float targetSpeed = sprinting ? SprintSpeed : MoveSpeed;
    if (m_Crouching) {
        targetSpeed *= 0.62f;
    }
    const glm::vec2 desiredVelXZ = (inputLen > 1e-4f)
        ? (moveInput / inputLen) * targetSpeed
        : glm::vec2(0.0f);
    const float velRate = (inputLen > 1e-4f) ? 9.0f : 11.0f;
    m_VelXZ = glm::mix(m_VelXZ, desiredVelXZ, 1.0f - std::exp(-velRate * dt));
    const float speedXZ = glm::length(m_VelXZ);

    if (std::abs(manualTurn) > 1e-4f) {
        m_ChassisYawRad = WrapAngleRad(m_ChassisYawRad + manualTurn * maxTurnRad);
    } else if (speedXZ > 0.25f) {
        const float moveYaw = std::atan2(m_VelXZ.x, m_VelXZ.y);
        const float deltaYaw = WrapAngleRad(moveYaw - m_ChassisYawRad);
        m_ChassisYawRad = WrapAngleRad(m_ChassisYawRad + std::clamp(deltaYaw, -maxTurnRad, maxTurnRad));
    }

    tc.Translation.x = std::clamp(tc.Translation.x + m_VelXZ.x * dt, -kFloorClampXZ, kFloorClampXZ);
    tc.Translation.z = std::clamp(tc.Translation.z + m_VelXZ.y * dt, -kFloorClampXZ, kFloorClampXZ);
    const glm::quat chassisRot = glm::angleAxis(m_ChassisYawRad, glm::vec3(0.0f, 1.0f, 0.0f));
    const glm::quat invChassisRot = glm::inverse(chassisRot);
    tc.Rotation = chassisRot;

    // 2. World-Pinned 4-Leg Spider Gait + Ramp/Step Ground Following
    std::array<glm::vec3, 4> idealGroundPos{};
    std::array<glm::vec3, 4> idealGroundNorm{};
    glm::vec2 leadXZ = m_VelXZ * 0.28f;
    const float leadLen = glm::length(leadXZ);
    if (leadLen > 0.95f) {
        leadXZ *= (0.95f / leadLen);
    }

    float avgGroundY = 0.0f;
    for (size_t i = 0; i < 4; ++i) {
        const glm::vec3 idealOffsetWorld = chassisRot * glm::vec3(kBindAnklePos[i].x, 0.0f, kBindAnklePos[i].z);
        const glm::vec2 sampleXZ(tc.Translation.x + idealOffsetWorld.x + leadXZ.x,
                                 tc.Translation.z + idealOffsetWorld.z + leadXZ.y);
        SampleGround(sampleXZ, tc.Translation.y, idealGroundPos[i], idealGroundNorm[i]);
        avgGroundY += idealGroundPos[i].y * 0.25f;

        if (!m_Legs[i].Initialized) {
            const glm::vec2 initXZ(tc.Translation.x + idealOffsetWorld.x, tc.Translation.z + idealOffsetWorld.z);
            glm::vec3 initHit(0.0f);
            glm::vec3 initNorm(0.0f, 1.0f, 0.0f);
            SampleGround(initXZ, tc.Translation.y, initHit, initNorm);
            m_Legs[i].PlantedWorldPos = initHit;
            m_Legs[i].CurrentWorldPos = initHit;
            m_Legs[i].StepStartPos = initHit;
            m_Legs[i].StepTargetPos = initHit;
            m_Legs[i].GroundNormal = initNorm;
            m_Legs[i].KneeDuckOffset = glm::vec3(0.0f);
            m_Legs[i].IsStepping = false;
            m_Legs[i].StepProgress = 0.0f;
            m_Legs[i].Initialized = true;
        }
    }

    // Check if any leg is currently mid-swing.
    bool anyStepping = false;
    for (const auto& leg : m_Legs) {
        if (leg.IsStepping) {
            anyStepping = true;
            break;
        }
    }

    if (!anyStepping) {
        constexpr std::array<std::array<int, 2>, 2> kPairs = {{{{ 0, 3 }}, {{ 1, 2 }}}};
        std::array<float, 2> pairErr = { 0.0f, 0.0f };
        for (int p = 0; p < 2; ++p) {
            for (int legIdx : kPairs[p]) {
                const glm::vec2 d(
                    idealGroundPos[legIdx].x - m_Legs[legIdx].PlantedWorldPos.x,
                    idealGroundPos[legIdx].z - m_Legs[legIdx].PlantedWorldPos.z);
                pairErr[p] = std::max(pairErr[p], glm::length(d));
            }
        }

        const int bestPair = (pairErr[0] >= pairErr[1]) ? 0 : 1;
        const float triggerDist = (speedXZ < 0.25f && bestPair != m_LastSteppedPair)
            ? 0.35f
            : std::max(0.4f, StepTriggerDistance);

        if (pairErr[bestPair] > triggerDist) {
            for (int legIdx : kPairs[bestPair]) {
                auto& leg = m_Legs[legIdx];
                leg.IsStepping = true;
                leg.StepProgress = 0.0f;
                leg.StepStartPos = leg.PlantedWorldPos;
                leg.StepTargetPos = idealGroundPos[legIdx];
                leg.GroundNormal = idealGroundNorm[legIdx];
            }
            m_LastSteppedPair = bestPair;
        }
    }

    const float effectiveStepDur = std::clamp(
        sprinting ? (StepDuration * 0.78f) : StepDuration, 0.12f, 0.6f);
    for (size_t i = 0; i < 4; ++i) {
        auto& leg = m_Legs[i];
        if (leg.IsStepping) {
            leg.StepProgress += dt / effectiveStepDur;
            if (leg.StepProgress < 0.55f) {
                leg.StepTargetPos = glm::mix(leg.StepTargetPos, idealGroundPos[i], 1.0f - std::exp(-12.0f * dt));
                leg.GroundNormal = idealGroundNorm[i];
            }
            const float t = std::clamp(leg.StepProgress, 0.0f, 1.0f);
            const float s = t * t * (3.0f - 2.0f * t);
            const float arcY = std::sin(kPi * t) * StepHeight;
            leg.CurrentWorldPos = glm::mix(leg.StepStartPos, leg.StepTargetPos, s);
            leg.CurrentWorldPos.y += arcY;
            if (leg.StepProgress >= 1.0f) {
                leg.IsStepping = false;
                leg.StepProgress = 0.0f;
                leg.PlantedWorldPos = leg.StepTargetPos;
                leg.CurrentWorldPos = leg.StepTargetPos;
                m_LandingBump = -0.07f;
            }
        } else {
            leg.CurrentWorldPos = leg.PlantedWorldPos;
        }
    }

    // Smoothly raise/lower chassis & estimate terrain slope pitch/roll from the 4 feet.
    if (!m_GroundYInitialized) {
        m_SmoothedGroundY = avgGroundY;
        m_GroundYInitialized = true;
    } else {
        m_SmoothedGroundY = glm::mix(m_SmoothedGroundY, avgGroundY, 1.0f - std::exp(-6.5f * dt));
    }
    tc.Translation.y = m_SmoothedGroundY + 0.300651f;

    const float frontY = 0.5f * (m_Legs[0].CurrentWorldPos.y + m_Legs[1].CurrentWorldPos.y);
    const float backY  = 0.5f * (m_Legs[2].CurrentWorldPos.y + m_Legs[3].CurrentWorldPos.y);
    const float leftY  = 0.5f * (m_Legs[0].CurrentWorldPos.y + m_Legs[2].CurrentWorldPos.y);
    const float rightY = 0.5f * (m_Legs[1].CurrentWorldPos.y + m_Legs[3].CurrentWorldPos.y);
    const float targetTerrainPitch = std::clamp(
        -std::atan2(frontY - backY, 8.21f), glm::radians(-22.0f), glm::radians(22.0f));
    const float targetTerrainRoll = std::clamp(
        -std::atan2(leftY - rightY, 5.98f), glm::radians(-18.0f), glm::radians(18.0f));
    const float slopeAlpha = 1.0f - std::exp(-5.0f * dt);
    m_TerrainPitch = glm::mix(m_TerrainPitch, targetTerrainPitch, slopeAlpha);
    m_TerrainRoll  = glm::mix(m_TerrainRoll, targetTerrainRoll, slopeAlpha);

    // Apply world-pinned ankle targets into RigControlOverrides.
    for (size_t i = 0; i < 4; ++i) {
        const glm::vec3 footTargetWorld = m_Legs[i].CurrentWorldPos + glm::vec3(0.0f, kBindAnklePos[i].y, 0.0f);
        const glm::vec3 localFoot = invChassisRot * (footTargetWorld - tc.Translation);
        glm::vec3 ctrlDelta = localFoot - kBindAnklePos[i];
        const float horizLen = glm::length(glm::vec2(ctrlDelta.x, ctrlDelta.z));
        if (horizLen > 1.75f) {
            const float scale = 1.75f / horizLen;
            ctrlDelta.x *= scale;
            ctrlDelta.z *= scale;
        }
        ctrlDelta.y = std::clamp(ctrlDelta.y, -1.4f, 2.0f);
        SetRigControlTransform(kLegCtrlNames[i], ctrlDelta, kIdentity);
    }

    // 3. Turret Aim + Barrel-Over-Leg Avoidance + Gun Depression Guard
    glm::vec3 aimWorld = m_AimWorldPos;
    if (TrackTargetMarker) {
        const auto targetEnt = FindEntityByTag("TargetMarker_Aim");
        if (targetEnt && targetEnt.HasComponent<Kite::TransformComponent>()) {
            aimWorld = targetEnt.GetComponent<Kite::TransformComponent>().Translation;
        }
    }

    const glm::vec3 localAim = invChassisRot * (aimWorld - tc.Translation);
    const glm::vec3 rawGunVec = localAim - kMainGunBindPos;
    const float rawGunLen = glm::length(rawGunVec);
    glm::vec3 gunDir = (std::isfinite(rawGunLen) && rawGunLen > 1e-4f)
        ? (rawGunVec / rawGunLen)
        : glm::vec3(0.0f, 0.25f, 0.968f);

    const glm::vec3 worldGunDir = chassisRot * gunDir;
    const glm::vec2 worldGunXZ = SafeNormXZ(glm::vec2(worldGunDir.x, worldGunDir.z),
                                            glm::vec2(std::sin(m_ChassisYawRad), std::cos(m_ChassisYawRad)));
    m_CurrentGunDirXZ = glm::vec3(worldGunXZ.x, 0.0f, worldGunXZ.y);

    const glm::vec2 localGunXZ = SafeNormXZ(glm::vec2(gunDir.x, gunDir.z), glm::vec2(0.0f, 1.0f));
    const float lowPitch = std::clamp((0.24f - gunDir.y) / 0.34f, 0.0f, 1.0f);
    float maxAvoid = 0.0f;
    for (size_t i = 0; i < 4; ++i) {
        glm::vec3 targetPvOffset(0.0f);
        if (BarrelAvoidance) {
            const glm::vec2 legXZ = SafeNormXZ(
                glm::vec2(kBindAnklePos[i].x, kBindAnklePos[i].z), glm::vec2(0.0f, 1.0f));
            const float align = glm::dot(localGunXZ, legXZ);
            const float avoid = SmoothStep01(0.72f, 0.96f, align) * lowPitch;
            maxAvoid = std::max(maxAvoid, avoid);
            targetPvOffset = glm::vec3(legXZ.x * 0.55f * avoid, -1.05f * avoid, legXZ.y * 0.55f * avoid);
        }
        m_Legs[i].KneeDuckOffset = glm::mix(m_Legs[i].KneeDuckOffset, targetPvOffset, 1.0f - std::exp(-10.0f * dt));
        SetRigControlTransform(kLegPvNames[i], m_Legs[i].KneeDuckOffset, kIdentity);
    }

    // Gentle gun depression guard when aiming low directly across a hip/leg.
    glm::vec3 guardedLocalAim = localAim;
    if (BarrelAvoidance && rawGunLen > 1e-4f) {
        const float minGunDirY = -0.08f + 0.14f * maxAvoid;
        if (gunDir.y < minGunDirY) {
            const float horizScale = std::sqrt(std::max(0.0f, 1.0f - minGunDirY * minGunDirY));
            const glm::vec3 guardedDir(localGunXZ.x * horizScale, minGunDirY, localGunXZ.y * horizScale);
            guardedLocalAim = kMainGunBindPos + guardedDir * std::max(rawGunLen, 5.0f);
        }
    }

    const glm::vec3 recoilMuzzleKick(0.0f, 0.35f * m_RecoilImpulse, 0.0f);
    SetRigControlTransform("cannon_ctrl", (guardedLocalAim - kCannonCtrlBindOffset) + recoilMuzzleKick, kIdentity);

    // 4. Body Suspension (Crouch + Walk Bob + Landing Bump + Terrain Slope + Directional Recoil Kick)
    m_CrouchBlend = glm::mix(m_CrouchBlend, m_Crouching ? 1.0f : 0.0f, 1.0f - std::exp(-8.0f * dt));
    m_LandingBump *= std::exp(-9.0f * dt);
    m_WalkBobPhase += dt * (2.5f + speedXZ * 1.4f);
    const float walkRatio = std::clamp(speedXZ / std::max(0.5f, MoveSpeed), 0.0f, 1.0f);
    const float walkBobY = std::sin(m_WalkBobPhase) * 0.06f * walkRatio;

    const glm::vec2 localRecoilDirXZ = SafeNormXZ(
        glm::vec2((invChassisRot * glm::vec3(m_RecoilDirXZ.x, 0.0f, m_RecoilDirXZ.y)).x,
                  (invChassisRot * glm::vec3(m_RecoilDirXZ.x, 0.0f, m_RecoilDirXZ.y)).z),
        glm::vec2(0.0f, 1.0f));
    const glm::vec3 recoilBodyOffset(
        -localRecoilDirXZ.x * 0.28f * m_RecoilImpulse,
        -m_CrouchBlend * CrouchDepth + walkBobY + m_LandingBump,
        -localRecoilDirXZ.y * 0.28f * m_RecoilImpulse);

    const glm::vec3 localRecoilAxis(-localRecoilDirXZ.y, 0.0f, localRecoilDirXZ.x);
    const glm::quat recoilPitchQ = glm::angleAxis(
        glm::radians(-5.5f * m_RecoilImpulse), glm::normalize(localRecoilAxis));
    const glm::quat terrainQ = glm::normalize(
        glm::angleAxis(m_TerrainRoll, glm::vec3(0.0f, 0.0f, 1.0f)) *
        glm::angleAxis(m_TerrainPitch, glm::vec3(1.0f, 0.0f, 0.0f)));
    SetRigControlTransform("base_ctrl", recoilBodyOffset, glm::normalize(recoilPitchQ * terrainQ));
}

KITE_REGISTER_SCRIPT(MechRigDemoScript)
