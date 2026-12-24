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

#include "LyraAIBotScript.hpp"

#include <Kite/AnimationComponents.hpp>
#include <Kite/Components.hpp>
#include <cmath>

KITE_REGISTER_SCRIPT(LyraAIBotScript)

void LyraAIBotScript::RegisterFields(Kite::ScriptFieldRegistry& reg) {
    reg.AddField("AlertWalkSpeed", &LyraAIBotScript::AlertWalkSpeed, 0.5f, 8.0f, "Patrol/investigate speed (m/s)");
    reg.AddField("CombatMoveSpeed", &LyraAIBotScript::CombatMoveSpeed, 1.0f, 12.0f, "Combat reposition speed (m/s)");
    reg.AddField("FootstepNoiseRadius", &LyraAIBotScript::FootstepNoiseRadius, 1.0f, 40.0f, "Footstep hearing stimulus radius (m)");
}

void LyraAIBotScript::OnCreate() {
    if (HasComponent<Kite::TransformComponent>()) {
        m_LastPos = GetComponent<Kite::TransformComponent>().Translation;
        m_HasLastPos = true;
    }
}

void LyraAIBotScript::OnUpdate(Kite::Timestep ts) {
    const float dt = ts.GetSeconds();
    if (dt <= 1e-5f || !HasComponent<Kite::TransformComponent>()) return;

    const glm::vec3 curPos = GetComponent<Kite::TransformComponent>().Translation;
    float horizSpeed = 0.0f;
    if (m_HasLastPos) {
        const glm::vec3 d = curPos - m_LastPos;
        horizSpeed = std::sqrt(d.x * d.x + d.z * d.z) / dt;
    }
    m_LastPos = curPos;
    m_HasLastPos = true;

    const bool inCombat = GetAIBlackboardBool("InCombat", false);
    const float alertLevel = GetAIBlackboardFloat("AlertLevel", 0.0f);

    // Emit periodic footsteps so nearby bots with AIPerception can react to patrol/combat movement
    if (horizSpeed > 0.75f) {
        m_FootstepTimer -= dt;
        if (m_FootstepTimer <= 0.0f) {
            m_FootstepTimer = inCombat ? 0.35f : 0.6f;
            (void)ReportAINoiseStimulus(curPos, FootstepNoiseRadius, inCombat ? 1.25f : 0.75f);
        }
    }

    if (HasComponent<Kite::AnimatorComponent>()) {
        auto& ac = GetComponent<Kite::AnimatorComponent>();
        ac.SetFloat("Speed", horizSpeed);
        ac.SetBool("IsMoving", horizSpeed > 0.25f);
        ac.SetBool("IsADS", inCombat);
        ac.SetFloat("AlertLevel", alertLevel);
    }
}

void LyraAIBotScript::NotifyDamageReceived(uint64_t attackerEntityId, float amount, const glm::vec3& hitPos) {
    (void)ReportAIDamageStimulus(0u, attackerEntityId, amount, hitPos);
    (void)SetAIBlackboardBool("InCombat", true);
    (void)SetAIBlackboardFloat("AlertLevel", 1.0f);
}
