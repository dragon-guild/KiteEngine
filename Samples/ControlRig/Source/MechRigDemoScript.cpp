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
#include <Kite/Scene.hpp>
#include <Kite/Input.hpp>
#include <Kite/KeyCodes.hpp>
#include <Kite/Log.hpp>

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>

namespace {
    // Matches cannon_ctrl bind offset produced by Samples/ControlRig/Tools/generate_mech_rig.py
    constexpr glm::vec3 kCannonCtrlBindOffset{ -0.0083f, 5.1395f, 4.4614f };
    constexpr float kTwoPi = 6.28318530718f;
} // namespace

void MechRigDemoScript::RegisterFields(Kite::ScriptFieldRegistry& reg) {
    reg.AddField("AutoDemo", &MechRigDemoScript::AutoDemo, "Live showcase animation (toggle: P to edit controls manually)");
    reg.AddField("TrackTargetMarker", &MechRigDemoScript::TrackTargetMarker, "Track TargetMarker_Aim entity with turret & main gun");
    reg.AddField("BodySwayAmplitude", &MechRigDemoScript::BodySwayAmplitude, 0.0f, 1.2f, "Vertical crouch/heave amplitude (m)");
    reg.AddField("StepHeight", &MechRigDemoScript::StepHeight, 0.0f, 1.5f, "Diagonal spider-gait foot lift height (m)");
    reg.AddField("RecoilKickCm", &MechRigDemoScript::RecoilKickCm, 0.0f, 120.0f, "Main gun recoil kick along bore (cm, Space to fire)");
}

void MechRigDemoScript::OnCreate() {
    m_Time = 0.0f;
    m_RecoilOffsetCm = 0.0f;
    m_RecoilTimer = 0.0f;
    m_PrevAutoDemo = AutoDemo;
    m_PrevP = false;
    m_PrevR = false;
    m_PrevSpace = false;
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

void MechRigDemoScript::TriggerRecoil() {
    m_RecoilOffsetCm = std::max(0.0f, RecoilKickCm);
}

void MechRigDemoScript::OnFixedUpdate(Kite::Timestep ts) {
    const float dt = std::clamp(ts.GetSeconds(), 0.0f, 0.05f);

    const bool pDown = Kite::Input::IsKeyPressed(Kite::KeyCode::P);
    if (pDown && !m_PrevP) {
        AutoDemo = !AutoDemo;
        if (!AutoDemo) {
            ResetAllRigControls();
            m_RecoilOffsetCm = 0.0f;
            KITE_INFO("MechRigDemo: Free Manual Mode enabled (drag controls in Control Rig Inspector, press P to resume demo).");
        } else {
            KITE_INFO("MechRigDemo: Auto Showcase enabled (P: manual mode, Space: fire recoil, R: reset pose).");
        }
    }
    m_PrevP = pDown;

    const bool rDown = Kite::Input::IsKeyPressed(Kite::KeyCode::R);
    if (rDown && !m_PrevR) {
        ResetAllRigControls();
        m_RecoilOffsetCm = 0.0f;
    }
    m_PrevR = rDown;

    const bool spaceDown = Kite::Input::IsKeyPressed(Kite::KeyCode::Space);
    if (spaceDown && !m_PrevSpace) {
        TriggerRecoil();
    }
    m_PrevSpace = spaceDown;

    if (m_PrevAutoDemo && !AutoDemo) {
        ResetAllRigControls();
    }
    m_PrevAutoDemo = AutoDemo;

    const glm::quat kIdentity(1.0f, 0.0f, 0.0f, 0.0f);

    // Smooth exponential return for main-gun recoil kick (works in both Auto & Manual modes when Space is pressed).
    if (m_RecoilOffsetCm > 0.05f) {
        // cannon_01 local +Y points backward along the barrel bore in parent space (cannon_02 sits at -Y).
        SetRigControlTransform("cannon_01_ctrl", glm::vec3(0.0f, m_RecoilOffsetCm, 0.0f), kIdentity);
        m_RecoilOffsetCm *= std::exp(-9.0f * dt);
        if (m_RecoilOffsetCm <= 0.05f) {
            m_RecoilOffsetCm = 0.0f;
            SetRigControlTransform("cannon_01_ctrl", glm::vec3(0.0f), kIdentity);
        }
    }

    if (!AutoDemo) {
        return;
    }

    m_Time += dt;
    m_RecoilTimer += dt;
    if (m_RecoilTimer >= 3.2f) {
        m_RecoilTimer = 0.0f;
        TriggerRecoil();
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
    if (TrackTargetMarker && HasComponent<Kite::TransformComponent>()) {
        const auto targetEnt = FindEntityByTag("TargetMarker_Aim");
        if (targetEnt && targetEnt.HasComponent<Kite::TransformComponent>()) {
            const auto& mechTc = GetComponent<Kite::TransformComponent>();
            const auto& tgtTc = targetEnt.GetComponent<Kite::TransformComponent>();
            const glm::vec3 localTarget = glm::inverse(glm::normalize(mechTc.Rotation)) *
                (tgtTc.Translation - mechTc.Translation);
            const glm::vec3 cannonDelta = localTarget - kCannonCtrlBindOffset;
            SetRigControlTransform("cannon_ctrl", cannonDelta, kIdentity);
        }
    }

    // 3. Alternating diagonal spider-gait stepping (flexes IKThreeBone + legpump + toe jiggle cords)
    const float phaseA = std::fmod(m_Time * 1.6f, kTwoPi);
    const float phaseB = std::fmod(phaseA + 3.14159265f, kTwoPi);
    auto evalStep = [&](float phase) -> glm::vec3 {
        const float lift = std::max(0.0f, std::sin(phase));
        const float liftSmooth = lift * lift;
        const float stride = std::cos(phase) * 0.35f;
        return glm::vec3(0.0f, liftSmooth * StepHeight, stride);
    };
    const glm::vec3 stepA = evalStep(phaseA);
    const glm::vec3 stepB = evalStep(phaseB);
    SetRigControlTransform("leg_fr_04_l_ctrl", stepA, kIdentity);
    SetRigControlTransform("leg_bk_04_r_ctrl", stepA, kIdentity);
    SetRigControlTransform("leg_fr_04_r_ctrl", stepB, kIdentity);
    SetRigControlTransform("leg_bk_04_l_ctrl", stepB, kIdentity);
}

KITE_REGISTER_SCRIPT(MechRigDemoScript)
