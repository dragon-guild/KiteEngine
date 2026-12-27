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
    float MoveSpeed = 4.0f;
    float SprintSpeed = 6.5f;
    float TurnSpeedDeg = 68.0f;
    float TurretTraverseDegPerSec = 78.0f;
    float GunElevationDegPerSec = 45.0f;
    float ReloadTime = 1.4f;
    float MuzzleVelocity = 160.0f;
    float ShellGravity = 9.81f;
    float StepTriggerDistance = 1.05f;
    float StepDuration = 0.26f;
    float CrouchDepth = 0.55f;
    float MouseSensitivity = 0.0018f;
    float CameraDistance = 14.5f;
    float BodySwayAmplitude = 0.40f;
    float StepHeight = 0.70f;
    float RecoilKickCm = 35.0f;

    static void RegisterFields(Kite::ScriptFieldRegistry& reg);

    void OnCreate() override;
    void OnFixedUpdate(Kite::Timestep ts) override;
    void OnLateUpdate(Kite::Timestep ts) override;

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

    struct ActiveShell {
        Kite::Entity Ent{};
        glm::vec3 Pos{ 0.0f };
        glm::vec3 Vel{ 0.0f };
        float Life = 0.0f;
        bool Active = false;
    };

    struct ActiveExplosion {
        Kite::Entity Ent{};
        glm::vec3 Pos{ 0.0f };
        float Timer = 0.0f;
        float Duration = 0.42f;
        bool Active = false;
    };

    Kite::Entity FindEntityByTag(const char* tag) const;
    Kite::Entity GetTargetMarkerEntity();
    bool SampleGround(const glm::vec2& worldXZ, float refY, glm::vec3& outHitPos, glm::vec3& outHitNorm) const;
    void EnsureFxPool();
    void SetEntityVisible(Kite::Entity ent, bool visible) const;
    void ResetFxState();
    void ResetGaitState();
    void TriggerRecoil(const glm::vec3& gunDirXZ);
    void FireCannon(const glm::vec3& muzzleWorld, const glm::vec3& barrelDirWorld);
    void SpawnExplosion(const glm::vec3& pos, const glm::vec3& hitNormal = glm::vec3(0.0f, 1.0f, 0.0f), float scaleMul = 1.0f);
    void UpdateBallisticsAndFx(float dt);
    void UpdateCameraAndAim(float dt);
    void UpdateReticleHUD(const glm::vec3& camPos, const glm::vec3& camFwd, float fovDeg);
    void UpdateAutoDemo(float dt);
    void UpdatePlayableMech(float dt);

    glm::vec3 m_SpawnPos{ 0.0f };
    glm::quat m_SpawnRot{ 1.0f, 0.0f, 0.0f, 0.0f };
    glm::vec2 m_VelXZ{ 0.0f };
    float m_ChassisYawRad = 0.0f;
    float m_TurretYawWorldRad = 0.0f;
    float m_GunPitchRad = 0.12f;
    float m_CamYawRad = 0.0f;
    float m_CamPitchRad = -0.18f;
    float m_CamDist = 14.5f;
    float m_RenderCamYawRad = 0.0f;
    float m_RenderCamPitchRad = -0.18f;
    float m_RenderCamDist = 14.5f;
    float m_RenderZoomBlend = 0.0f;
    glm::vec3 m_SmoothedPivot{ 0.0f };
    bool m_CamInitialized = false;
    glm::vec3 m_SmoothedAimDirWorld{ 0.0f, 0.14f, 0.99f };
    float m_SmoothedMaxAvoid = 0.0f;

    bool m_GunnerZoom = false;
    float m_ZoomBlend = 0.0f;
    float m_CamShake = 0.0f;
    float m_ReloadCooldown = 0.0f;

    bool m_Crouching = false;
    float m_CrouchBlend = 0.0f;
    float m_WalkBobPhase = 0.0f;
    float m_LandingBump = 0.0f;
    float m_TerrainPitch = 0.0f;
    float m_TerrainRoll = 0.0f;
    float m_SmoothedGroundY = 0.30f;
    bool m_GroundYInitialized = false;

    glm::vec3 m_DesiredAimWorldPos{ 0.0f, 4.2f, 22.0f };
    glm::vec3 m_ActualAimWorldPos{ 0.0f, 4.2f, 22.0f };
    glm::vec3 m_CurrentBarrelDirWorld{ 0.0f, 0.12f, 0.99f };
    glm::vec3 m_CurrentGunDirXZ{ 0.0f, 0.0f, 1.0f };
    glm::vec3 m_CurrentMuzzleWorld{ 0.0f, 4.0f, 5.5f };

    float m_RecoilOffsetCm = 0.0f;
    float m_RecoilImpulse = 0.0f;
    glm::vec2 m_RecoilDirXZ{ 0.0f, 1.0f };
    float m_RecoilTimer = 0.0f;

    std::array<LegGaitState, 4> m_Legs{};
    int m_LastSteppedPair = 1;

    bool m_FxPoolReady = false;
    uint64_t m_TickCounter = 0ull;
    uint32_t m_VfxSeedCounter = 100u;
    enum class WeaponMode : uint8_t { CannonHE = 0, LaserCutter = 1, GravityGun = 2 };
    WeaponMode m_WeaponMode = WeaponMode::CannonHE;
    Kite::Entity m_TargetMarkerEnt{};
    glm::vec3 m_LastTraceMuzzlePos{ 0.0f };
    glm::vec3 m_LastTraceBarrelDir{ 0.0f, 0.0f, 1.0f };
    float m_LastTraceZeroRange = -1.0f;
    float m_TraceRefreshAccum = 1.0f;
    Kite::Entity m_LaserBeamEnt{};
    Kite::Entity m_MuzzleFlashEnt{};
    Kite::Entity m_TurretServoAudioEnt{};
    float m_TurretServoGain = 0.0f;
    bool m_WasReloading = false;
    float m_MuzzleFlashTimer = 0.0f;
    std::array<ActiveShell, 6> m_Shells{};
    std::array<ActiveExplosion, 4> m_Explosions{};

    float m_Time = 0.0f;
    bool m_PrevAutoDemo = false;
    bool m_PrevP = false;
    bool m_PrevR = false;
    bool m_PrevT = false;
    bool m_PrevC = false;
    bool m_PrevV = false;
    bool m_PrevSpace = false;
    bool m_PrevLMB = false;
    bool m_PrevRMB = false;
    bool m_PrevKey1 = false;
    bool m_PrevKey2 = false;
    bool m_PrevKey3 = false;
};
