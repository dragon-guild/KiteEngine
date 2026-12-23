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
#include <Kite/Scene.hpp>
#include <cmath>

class VFXOrbiterScript : public Kite::ScriptableEntity {
public:
    float OrbitSpeed = 1.6f;
    float OrbitRadius = 0.65f;

    static void RegisterFields(Kite::ScriptFieldRegistry& reg) {
        reg.AddField("VFXOrbiter.OrbitSpeed", &VFXOrbiterScript::OrbitSpeed);
        reg.AddField("VFXOrbiter.OrbitRadius", &VFXOrbiterScript::OrbitRadius);
    }

    void OnCreate() override {
        m_Origin = GetEntity().GetComponent<Kite::TransformComponent>().Translation;
        m_Handle = GetEntityVFXHandle();
    }

    void OnUpdate(Kite::Timestep ts) override {
        m_Time += ts.GetSeconds();
        if (!IsVFXHandleValid(m_Handle)) m_Handle = GetEntityVFXHandle();
        auto& xf = GetEntity().GetComponent<Kite::TransformComponent>();
        xf.Translation.x = m_Origin.x + std::cos(m_Time * OrbitSpeed) * OrbitRadius;
        xf.Translation.z = m_Origin.z + std::sin(m_Time * OrbitSpeed) * OrbitRadius;
    }

private:
    glm::vec3 m_Origin{0.0f};
    float m_Time = 0.0f;
    Kite::ScriptVFXHandle m_Handle{};
};

KITE_REGISTER_SCRIPT(VFXOrbiterScript)
