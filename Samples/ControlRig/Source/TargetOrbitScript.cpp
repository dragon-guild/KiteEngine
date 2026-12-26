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

#include "TargetOrbitScript.hpp"

#include <Kite/Components.hpp>
#include <Kite/Input.hpp>
#include <Kite/KeyCodes.hpp>

#include <cmath>

void TargetOrbitScript::RegisterFields(Kite::ScriptFieldRegistry& reg) {
    reg.AddField("AutoOrbit", &TargetOrbitScript::AutoOrbit, "Orbit figure-8 path in front of Mech (toggle: T)");
    reg.AddField("RadiusX", &TargetOrbitScript::RadiusX, 0.5f, 12.0f, "Horizontal sweep width (m)");
    reg.AddField("BobY", &TargetOrbitScript::BobY, 0.0f, 4.0f, "Vertical arc amplitude (m)");
    reg.AddField("DepthZ", &TargetOrbitScript::DepthZ, 0.0f, 5.0f, "Depth variation (m)");
    reg.AddField("Speed", &TargetOrbitScript::Speed, -3.0f, 3.0f, "Orbit speed (rad/s)");
}

void TargetOrbitScript::OnCreate() {
    m_Time = 0.0f;
    m_PrevToggleKey = false;
    if (HasComponent<Kite::TransformComponent>()) {
        Center = GetComponent<Kite::TransformComponent>().Translation;
    }
}

void TargetOrbitScript::OnFixedUpdate(Kite::Timestep ts) {
    const bool tDown = Kite::Input::IsKeyPressed(Kite::KeyCode::T);
    if (tDown && !m_PrevToggleKey) {
        AutoOrbit = !AutoOrbit;
    }
    m_PrevToggleKey = tDown;

    if (!AutoOrbit || !HasComponent<Kite::TransformComponent>()) {
        return;
    }

    m_Time += Speed * ts.GetSeconds();
    auto& tc = GetComponent<Kite::TransformComponent>();
    tc.Translation.x = Center.x + std::sin(m_Time) * RadiusX;
    tc.Translation.y = Center.y + std::sin(m_Time * 2.0f) * BobY;
    tc.Translation.z = Center.z + std::cos(m_Time) * DepthZ;
}

KITE_REGISTER_SCRIPT(TargetOrbitScript)
