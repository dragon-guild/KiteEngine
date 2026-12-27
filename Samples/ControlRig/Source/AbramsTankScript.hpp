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
#include <cstdint>

class AbramsTankScript : public Kite::ScriptableEntity {
public:
    bool FollowCamera = true;
    float MaxForwardSpeed = 16.0f;
    float MaxReverseSpeed = 7.0f;
    float EngineForceN = 280000.0f;
    float TurnTorqueNm = 420000.0f;
    float TurretTraverseDegPerSec = 42.0f;
    float GunElevationDegPerSec = 24.0f;
    float ReloadTime = 2.2f;
    float MuzzleVelocity = 190.0f;
    float ShellGravity = 9.81f;
    float RecoilKickCm = 38.0f;
    float MouseSensitivity = 0.0018f;
    float CameraDistance = 12.5f;

    static void RegisterFields(Kite::ScriptFieldRegistry& reg);

    void OnCreate() override;
    void OnFixedUpdate(Kite::Timestep ts) override;
    void OnLateUpdate(Kite::Timestep ts) override;

private:
    struct ActiveShell {
        Kite::Entity Ent{};
        glm::vec3 Pos{ 0.0f };
        glm::vec3 Vel{ 0.0f };
        float Life = 0.0f;
        bool Active = false;
    };

    Kite::Entity FindEntityByTag(const char* tag) const;
    void EnsureFxPool();
    void SetEntityVisible(Kite::Entity ent, bool visible) const;
    void ResetFxState();
    void ResetRigControls();
    void UpdateSuspensionAndDrive(float dt, bool isDriven, bool blocked);
    void UpdateTurretAndAim(float dt, bool isDriven, bool blocked, bool cursorLocked);
    void FireCannon(const glm::vec3& muzzleWorld, const glm::vec3& barrelDirWorld);
    void SpawnExplosion(const glm::vec3& pos, const glm::vec3& hitNormal, float scaleMul);
    void UpdateBallisticsAndFx(float dt);
    void UpdateReticleHUD(const glm::vec3& camPos, const glm::vec3& camFwd, float fovDeg);

    glm::vec3 m_SpawnPos{ 8.5f, 0.35f, 2.0f };
    glm::quat m_SpawnRot{ 0.70710678f, 0.0f, -0.70710678f, 0.0f };

    // Turret & gun state (hull-local angles)
    float m_TurretYawLocalRad = 0.0f;
    float m_GunPitchLocalRad = 0.05f;
    float m_TurretYawWorldTargetRad = 0.0f;
    float m_GunPitchWorldTargetRad = 0.05f;

    // Camera state
    float m_CamYawRad = 0.0f;
    float m_CamPitchRad = -0.18f;
    float m_CamDist = 12.5f;
    float m_RenderCamYawRad = 0.0f;
    float m_RenderCamPitchRad = -0.18f;
    float m_RenderCamDist = 12.5f;
    float m_RenderZoomBlend = 0.0f;
    glm::vec3 m_SmoothedPivot{ 0.0f };
    bool m_CamInitialized = false;
    bool m_GunnerZoom = false;
    float m_CamShake = 0.0f;

    // Track & suspension state
    float m_LeftWheelAngleRad = 0.0f;
    float m_RightWheelAngleRad = 0.0f;
    std::array<float, 7> m_LeftSuspM{};
    std::array<float, 7> m_RightSuspM{};
    float m_SpeedKmh = 0.0f;

    // Weapons & recoil
    float m_ReloadCooldown = 0.0f;
    bool m_WasReloading = false;
    float m_RecoilOffsetCm = 0.0f;
    float m_MuzzleFlashTimer = 0.0f;
    glm::vec3 m_CurrentMuzzleWorld{ 0.0f };
    glm::vec3 m_CurrentBarrelDirWorld{ 0.0f, 0.0f, 1.0f };
    glm::vec3 m_DesiredAimWorldPos{ 0.0f, 2.5f, 40.0f };
    glm::vec3 m_ActualAimWorldPos{ 0.0f, 2.5f, 40.0f };

    // Edge triggers & counters
    uint64_t m_TickCounter = 0ull;
    uint32_t m_VfxSeedCounter = 500u;
    bool m_PrevV = false;
    bool m_PrevR = false;
    bool m_PrevSpace = false;
    bool m_PrevLMB = false;
    bool m_FxPoolReady = false;
    Kite::Entity m_MuzzleFlashEnt{};
    std::array<ActiveShell, 6> m_Shells{};
};
