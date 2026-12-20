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
