#pragma once

#include <Kite/ScriptableEntity.hpp>
#include <Kite/ScriptRegistry.hpp>
#include <Kite/ScriptField.hpp>

#include <glm/glm.hpp>

class LyraControlScript : public Kite::ScriptableEntity {
public:
    bool AutoShowcase = false;
    bool StrafeMode = true;
    float WalkSpeed = 3.0f;
    float JogSpeed = 6.0f;
    float CrouchSpeed = 3.0f;
    float TurnSpeed = 12.0f;
    float MouseSensitivity = 0.18f;
    bool InvertMouseX = false;
    bool InvertMouseY = false;
    float MeshForwardYawOffsetDeg = 0.0f;

    static void RegisterFields(Kite::ScriptFieldRegistry& reg);

    void OnCreate() override;
    void OnFixedUpdate(Kite::Timestep ts) override;

private:
    bool m_IsCrouching = false;
    bool m_FootIKUserEnabled = true;
    bool m_AnimPaused = false;
    float m_PlaybackSpeed = 1.0f;
    float m_ShowcaseTime = 0.0f;
    float m_PivotTimer = 0.0f;
    float m_PivotCooldown = 0.0f;
    glm::vec3 m_DesiredFaceDir{ 0.0f, 0.0f, -1.0f };
    glm::vec2 m_LastBlendParam{ 0.0f, 0.0f };
    glm::vec2 m_StopBlendParam{ 0.0f, 3.0f };
    glm::vec3 m_PrevPosition{ 0.0f };
    bool m_HasPrevPosition = false;
    bool m_WasMoving = false;
};
