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

#include "LookAtOrbitScript.hpp"

#include <Kite/Components.hpp>

#include <cmath>

void LookAtOrbitScript::RegisterFields(Kite::ScriptFieldRegistry& reg) {
    reg.AddField("Radius", &LookAtOrbitScript::Radius, 0.2f, 12.0f, "Orbit radius (m)");
    reg.AddField("AngularSpeed", &LookAtOrbitScript::AngularSpeed, -5.0f, 5.0f, "Orbit speed (rad/s)");
    reg.AddField("BobAmplitude", &LookAtOrbitScript::BobAmplitude, 0.0f, 2.0f, "Vertical sine wave height (m)");
}

void LookAtOrbitScript::OnCreate() {
    m_Angle = 0.0f;
    if (HasComponent<Kite::TransformComponent>()) {
        Center = GetComponent<Kite::TransformComponent>().Translation;
    }
}

void LookAtOrbitScript::OnFixedUpdate(Kite::Timestep ts) {
    if (!HasComponent<Kite::TransformComponent>()) {
        return;
    }
    m_Angle += AngularSpeed * ts.GetSeconds();
    auto& tc = GetComponent<Kite::TransformComponent>();
    tc.Translation.x = Center.x + std::sin(m_Angle) * Radius;
    tc.Translation.y = Center.y + std::sin(m_Angle * 1.7f) * BobAmplitude;
    tc.Translation.z = Center.z + (std::cos(m_Angle) - 1.0f) * (Radius * 0.45f);
}

KITE_REGISTER_SCRIPT(LookAtOrbitScript)
