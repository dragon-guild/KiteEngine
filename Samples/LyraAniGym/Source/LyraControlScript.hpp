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

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <glm/glm.hpp>

namespace Kite {
    class CompiledControllerProgram;
    class CompiledMontage;
    struct PawnControlInputComponent;
}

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
    void OnDestroy() override;
    void OnFixedUpdate(Kite::Timestep ts) override;
    void OnLateUpdate(Kite::Timestep ts) override;

private:
    enum class WeaponStance : uint8_t { Unarmed = 0, Pistol = 1, Rifle = 2 };
    enum class CardinalDir : uint8_t { Forward = 0, Backward = 1, Left = 2, Right = 3 };

    void EnsureWeaponAssetsLoaded();
    Kite::Entity FindWeaponEntity(const char* tag) const;
    void SyncWeaponVisuals();
    void TriggerActiveWeaponAnim(const char* triggerName);
    void RegisterPoseMenuActions();
    void SyncPoseMenuUI();
    void SetWeaponStance(WeaponStance stance, bool playEquipMontage = true);
    void OpenOverlayMenu(bool holdMode);
    void CloseOverlayMenu(bool commitPendingOverlay);
    void CyclePendingOverlay(int delta);
    void TriggerFire(bool autoEquipIfUnarmed = false);
    void TriggerReload(bool autoEquipIfUnarmed = false);
    void TriggerMelee(bool autoEquipIfUnarmed = false);
    void TriggerGrenade(bool autoEquipRifle = false);
    void TriggerHitReact();
    void ToggleCrouch();
    void ToggleADS();
    void ToggleStrafe();
    void ToggleShowcase();
    void ToggleFootIK();
    void ToggleAimOffset();
    void ToggleLookAtIK();
    void UpdateADSCamera(float dt, bool aiming);
    void EnsureCombatFXPool();
    void DestroyCombatFXPool();
    void UpdateCombatFX(float dt);
    void ResetWeaponReload();
    glm::vec3 GetActiveMuzzleWorldPos(const glm::vec3& fallbackOrigin, const glm::vec3& aimDir) const;
    void SpawnBulletTracer(const glm::vec3& start, const glm::vec3& end, float speed, float length);
    void SpawnImpactEffects(const glm::vec3& hitPos, const glm::vec3& hitNormal, const glm::vec3& shotDir, bool isRifle);
    void TriggerMuzzleFlash(const glm::vec3& muzzlePos, const glm::vec3& shotDir);
    void ExecuteWeaponShot(const glm::vec3& camPos,
                           const glm::vec3& camRayDir,
                           const glm::vec3& aimOrigin,
                           Kite::PawnControlInputComponent& pawn);
    float NextRand01();
    float NextRandSigned();
    std::string GetActiveLocomotionStateName() const;
    bool CompleteTurnSnapIfNeeded();
    void TriggerPendingJumpRecoveryIfReady();
    void UpdateFootstepAudio(float dt);

    struct WeaponAmmoState {
        int Mag = 0;
        int MagSize = 0;
        int Reserve = 0;
        int MaxReserve = 0;
    };

    struct TracerSlot {
        Kite::Entity Entity;
        glm::vec3 Start{ 0.0f };
        glm::vec3 Dir{ 0.0f, 0.0f, -1.0f };
        float TotalDist = 0.0f;
        float Traveled = 0.0f;
        float Speed = 160.0f;
        float Length = 2.0f;
        bool Active = false;
    };

    std::shared_ptr<const Kite::CompiledControllerProgram> m_PistolLayerProgram;
    std::shared_ptr<const Kite::CompiledMontage> m_MtgPistolFire;
    std::shared_ptr<const Kite::CompiledMontage> m_MtgPistolReload;
    std::shared_ptr<const Kite::CompiledMontage> m_MtgPistolEquip;
    std::shared_ptr<const Kite::CompiledMontage> m_MtgPistolMelee;
    std::shared_ptr<const Kite::CompiledControllerProgram> m_RifleLayerProgram;
    std::shared_ptr<const Kite::CompiledMontage> m_MtgRifleFire;
    std::shared_ptr<const Kite::CompiledMontage> m_MtgRifleReload;
    std::shared_ptr<const Kite::CompiledMontage> m_MtgRifleEquip;
    std::shared_ptr<const Kite::CompiledMontage> m_MtgRifleMelee;
    std::shared_ptr<const Kite::CompiledMontage> m_MtgRifleGrenadeToss;
    std::shared_ptr<const Kite::CompiledMontage> m_MtgHitReact;
    bool m_WeaponAssetsLoaded = false;
    WeaponStance m_WeaponStance = WeaponStance::Unarmed;
    bool m_IsADS = false;
    bool m_EffectiveADS = false;
    float m_CrosshairBloomTimer = 0.0f;
    bool m_CameraDefaultsCaptured = false;
    float m_BaseCameraLength = 3.8f;
    glm::vec3 m_BaseCameraSocketOffset{ 0.0f, 0.2f, 0.0f };
    float m_BaseCameraFOV = 52.0f;
    uint64_t m_ActiveUpperMontage = 0;

    // Weapon combat state (ammo, firing cadence, reload, recoil, pooled FX)
    WeaponAmmoState m_PistolAmmo{ 12, 12, 72, 72 };
    WeaponAmmoState m_RifleAmmo{ 30, 30, 120, 120 };
    float m_FireCooldown = 0.0f;
    float m_DryFireCooldown = 0.0f;
    float m_ReloadTimer = 0.0f;
    bool m_IsReloading = false;
    WeaponStance m_ReloadStance = WeaponStance::Unarmed;
    float m_RecoilAccumPitch = 0.0f;
    uint32_t m_RngState = 0x5A17E3C1u;

    bool m_CombatFXInitialized = false;
    Kite::Entity m_FXRootEnt;
    Kite::Entity m_MuzzleFlashEnt;
    float m_MuzzleFlashTimer = 0.0f;
    float m_MuzzleFlashDuration = 0.045f;
    std::array<TracerSlot, 8> m_Tracers{};
    size_t m_TracerCursor = 0;
    std::array<Kite::Entity, 20> m_BulletDecals{};
    size_t m_BulletDecalCursor = 0;
    glm::vec3 m_LastCamPos{ 0.0f };
    glm::vec3 m_LastCamRayDir{ 0.0f, 0.0f, -1.0f };
    glm::vec3 m_LastAimOrigin{ 0.0f };

    bool m_IsCrouching = false;
    bool m_FootIKUserEnabled = true;
    bool m_AimOffsetUserEnabled = true;
    bool m_AnimPaused = false;
    float m_PlaybackSpeed = 1.0f;
    float m_ShowcaseTime = 0.0f;
    float m_PivotTimer = 0.0f;
    float m_PivotCooldown = 0.0f;
    glm::vec3 m_DesiredFaceDir{ 0.0f, 0.0f, -1.0f };
    glm::vec3 m_LastValidWishDir{ 0.0f, 0.0f, -1.0f };
    CardinalDir m_CardinalDir = CardinalDir::Forward;
    float m_AnimSpeed = 3.0f;
    glm::vec2 m_LatchedPivotBlend{ 0.0f, 3.0f };
    bool m_PivotBlendLocked = false;
    float m_StopGraceTimer = 0.0f;
    float m_MoveSustainTimer = 0.0f;
    glm::vec2 m_StopBlendParam{ 0.0f, 3.0f };
    glm::vec3 m_PrevPosition{ 0.0f };
    bool m_HasPrevPosition = false;
    bool m_WasMoving = false;

    // Wave 2: Turn-in-Place (root bone bakes +/-90 or +/-180 deg rotation inside the clip)
    int32_t m_TurnInPlaceDir = 0;
    float m_TurnPulseTimer = 0.0f;
    float m_TurnInPlaceTimer = 0.0f;
    float m_TurnStartYaw = 0.0f;
    float m_TurnTargetYaw = 0.0f;
    bool m_TurnActive = false;
    bool m_TurnStateEntered = false;
    float m_LastCameraYawDeg = 0.0f;

    // Wave 2: Idle breaks (Fidget / Scan alternating after standing idle)
    float m_IdleTimer = 0.0f;
    float m_IdleBreakPulseTimer = 0.0f;
    int32_t m_NextIdleBreak = 1;
    int32_t m_ActiveIdleBreak = 0;

    // Wave 2: Jump recovery additive action on landing (deferred until base FSM leaves Land)
    bool m_WasGrounded = true;
    bool m_PendingJumpRecovery = false;
    float m_AirTime = 0.0f;
    float m_PeakDownwardSpeed = 0.0f;

    // Bone-driven footstep detection
    struct FootPlantTracker {
        int BoneIndex = -1;
        bool Initialized = false;
        bool Armed = false;
        float PrevLocalY = 0.0f;
        float MinLocalY = 0.0f;
        float PeakLocalY = 0.0f;
        float Cooldown = 0.0f;
    };
    FootPlantTracker m_LeftFoot{};
    FootPlantTracker m_RightFoot{};
    bool m_FootBonesResolved = false;
    float m_GlobalFootstepCooldown = 0.0f;
    float m_FootstepSuppressTimer = 0.0f;

    // ALS-style Overlay & Pose Selector UI
    bool m_OverlayMenuOpen = false;
    bool m_OverlayMenuHoldMode = false;
    bool m_RestoreCursorLockOnMenuClose = false;
    WeaponStance m_PendingOverlay = WeaponStance::Unarmed;
    int m_WeaponWarmupTicks = 0;
};
