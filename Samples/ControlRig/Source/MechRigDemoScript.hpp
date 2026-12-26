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
#include <glm/gtc/quaternion.hpp>

#include <array>

class MechRigDemoScript : public Kite::ScriptableEntity {
public:
    bool AutoDemo = false;
    bool TrackTargetMarker = false;
    bool FollowCamera = true;
    bool BarrelAvoidance = true;
    float MoveSpeed = 3.8f;
    float SprintSpeed = 6.2f;
    float TurnSpeedDeg = 75.0f;
    float StepTriggerDistance = 1.05f;
    float StepDuration = 0.26f;
    float CrouchDepth = 0.55f;
    float MouseSensitivity = 0.0032f;
    float CameraDistance = 15.5f;
    float BodySwayAmplitude = 0.40f;
    float StepHeight = 0.70f;
    float RecoilKickCm = 35.0f;

    static void RegisterFields(Kite::ScriptFieldRegistry& reg);

    void OnCreate() override;
    void OnUpdate(Kite::Timestep ts) override;
    void OnFixedUpdate(Kite::Timestep ts) override;

private:
    struct LegGaitState {
        glm::vec3 PlantedWorldPos{ 0.0f };
        glm::vec3 CurrentWorldPos{ 0.0f };
        glm::vec3 StepStartPos{ 0.0f };
        glm::vec3 StepTargetPos{ 0.0f };
        glm::vec3 GroundNormal{ 0.0f, 1.0f, 0.0f };
        glm::vec3 KneeDuckOffset{ 0.0f };
        bool IsStepping = false;
        float StepProgress = 0.0f;
        bool Initialized = false;
    };

    Kite::Entity FindEntityByTag(const char* tag) const;
    bool SampleGround(const glm::vec2& worldXZ, float refY, glm::vec3& outHitPos, glm::vec3& outHitNorm) const;
    void ResetGaitState();
    void TriggerRecoil(const glm::vec3& gunDirXZ);
    void UpdateCameraAndAim(float dt);
    void UpdateAutoDemo(float dt);
    void UpdatePlayableMech(float dt);

    glm::vec3 m_SpawnPos{ 0.0f };
    glm::quat m_SpawnRot{ 1.0f, 0.0f, 0.0f, 0.0f };
    glm::vec2 m_VelXZ{ 0.0f };
    float m_ChassisYawRad = 0.0f;
    float m_CamYawRad = 0.0f;
    float m_CamPitchRad = -0.22f;
    float m_CamDist = 15.5f;
    glm::vec3 m_SmoothedCamPos{ 0.0f };
    bool m_CamInitialized = false;

    bool m_Crouching = false;
    float m_CrouchBlend = 0.0f;
    float m_WalkBobPhase = 0.0f;
    float m_LandingBump = 0.0f;
    float m_TerrainPitch = 0.0f;
    float m_TerrainRoll = 0.0f;
    float m_SmoothedGroundY = 0.30f;
    bool m_GroundYInitialized = false;

    glm::vec3 m_AimWorldPos{ 0.0f, 4.2f, 9.5f };
    glm::vec3 m_CurrentGunDirXZ{ 0.0f, 0.0f, 1.0f };
    float m_RecoilOffsetCm = 0.0f;
    float m_RecoilImpulse = 0.0f;
    glm::vec2 m_RecoilDirXZ{ 0.0f, 1.0f };
    float m_RecoilTimer = 0.0f;

    std::array<LegGaitState, 4> m_Legs{};
    int m_LastSteppedPair = 1;

    float m_Time = 0.0f;
    bool m_PrevAutoDemo = false;
    bool m_PrevP = false;
    bool m_PrevR = false;
    bool m_PrevT = false;
    bool m_PrevC = false;
    bool m_PrevSpace = false;
    bool m_PrevLMB = false;
};
