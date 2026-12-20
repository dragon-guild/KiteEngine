#pragma once

#include <Kite/ScriptableEntity.hpp>
#include <Kite/ScriptRegistry.hpp>
#include <Kite/ScriptField.hpp>

#include <glm/glm.hpp>

class LookAtOrbitScript : public Kite::ScriptableEntity {
public:
    glm::vec3 Center{ 0.0f, 1.65f, -4.5f };
    float Radius = 2.6f;
    float AngularSpeed = 0.85f;
    float BobAmplitude = 0.35f;

    static void RegisterFields(Kite::ScriptFieldRegistry& reg);

    void OnCreate() override;
    void OnFixedUpdate(Kite::Timestep ts) override;

private:
    float m_Angle = 0.0f;
};
