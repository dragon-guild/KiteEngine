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

#include <cstdint>
#include <memory>
#include <string>
#include <glm/glm.hpp>

namespace Kite {
    class CompiledControllerProgram;
    class CompiledMontage;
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
    std::string GetActiveLocomotionStateName() const;
    bool CompleteTurnSnapIfNeeded();
    void TriggerPendingJumpRecoveryIfReady();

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
    glm::vec3 m_AnimMoveDir{ 0.0f, 0.0f, -1.0f };
    bool m_HasAnimMoveDir = false;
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

    // ALS-style Overlay & Pose Selector UI
    bool m_OverlayMenuOpen = false;
    bool m_OverlayMenuHoldMode = false;
    bool m_RestoreCursorLockOnMenuClose = false;
    WeaponStance m_PendingOverlay = WeaponStance::Unarmed;
    int m_WeaponWarmupTicks = 0;
};
