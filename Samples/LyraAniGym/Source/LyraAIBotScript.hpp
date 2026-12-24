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

#include <Kite/ScriptableEntity.hpp>
#include <Kite/ScriptRegistry.hpp>
#include <Kite/ScriptField.hpp>

#include <glm/glm.hpp>

// Bridges kite.ai/AIAgent Blackboard state to Lyra_Manny_Controller parameters
// using the ABI-v5-safe ScriptableEntity AI helpers (zero Plugins/AI include).
class LyraAIBotScript : public Kite::ScriptableEntity {
public:
    float AlertWalkSpeed = 3.0f;
    float CombatMoveSpeed = 5.5f;
    float FootstepNoiseRadius = 10.0f;

    static void RegisterFields(Kite::ScriptFieldRegistry& reg);

    void OnCreate() override;
    void OnUpdate(Kite::Timestep ts) override;

    void NotifyDamageReceived(uint64_t attackerEntityId, float amount, const glm::vec3& hitPos);

private:
    glm::vec3 m_LastPos{ 0.0f };
    bool m_HasLastPos = false;
    float m_FootstepTimer = 0.0f;
};
