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

#include "LyraControlScript.hpp"

#include <Kite/Components.hpp>
#include <Kite/CameraComponents.hpp>
#include <Kite/DecalComponents.hpp>
#include <Kite/DecalProjectionHelper.hpp>
#include <Kite/LightingComponents.hpp>
#include <Kite/PhysicsScene.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneVFXSystem.hpp>
#include <Kite/AnimationAssetCodec.hpp>
#include <Kite/AnimationMontage.hpp>
#include <Kite/AnimationResources.hpp>
#include <Kite/AssetManager.hpp>
#include <Kite/DistanceMatching.hpp>
#include <Kite/ScriptComponents.hpp>
#include <Kite/AnimationComponents.hpp>
#include <Kite/Input.hpp>
#include <Kite/KeyCodes.hpp>
#include <Kite/Log.hpp>

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>

void LyraControlScript::RegisterFields(Kite::ScriptFieldRegistry& reg) {
    reg.AddField("AutoShowcase", &LyraControlScript::AutoShowcase, "Auto-cycle Idle / 4-way Walk / 4-way Jog / Crouch (toggle: P)");
    reg.AddField("StrafeMode", &LyraControlScript::StrafeMode, "Strafe-lock facing camera (toggle: Tab)");
    reg.AddField("WalkSpeed", &LyraControlScript::WalkSpeed, 0.5f, 8.0f, "Walking speed (m/s) matching Lyra Walk clips (~3.0)");
    reg.AddField("JogSpeed", &LyraControlScript::JogSpeed, 1.5f, 12.0f, "Jogging speed (m/s) matching Lyra Jog clips (~6.0)");
    reg.AddField("CrouchSpeed", &LyraControlScript::CrouchSpeed, 0.5f, 6.0f, "Crouch walk speed (m/s) matching Lyra Crouch clips (~3.0)");
    reg.AddField("TurnSpeed", &LyraControlScript::TurnSpeed, 1.0f, 30.0f, "Facing slerp rate (1/s)");
    reg.AddField("MouseSensitivity", &LyraControlScript::MouseSensitivity, 0.02f, 2.0f, "Right-mouse camera orbit sensitivity");
    reg.AddField("InvertMouseX", &LyraControlScript::InvertMouseX, "Invert horizontal mouse look");
    reg.AddField("InvertMouseY", &LyraControlScript::InvertMouseY, "Invert vertical mouse look");
    reg.AddField("MeshForwardYawOffsetDeg", &LyraControlScript::MeshForwardYawOffsetDeg, -180.0f, 180.0f, "Extra yaw offset for skeletal rest pose forward axis");
}

void LyraControlScript::OnCreate() {
    m_IsCrouching = false;
    m_FootIKUserEnabled = true;
    m_AimOffsetUserEnabled = true;
    m_AnimPaused = false;
    m_PlaybackSpeed = 1.0f;
    m_ShowcaseTime = 0.0f;
    m_PivotTimer = 0.0f;
    m_PivotCooldown = 0.0f;
    m_DesiredFaceDir = glm::vec3(0.0f, 0.0f, -1.0f);
    m_LastValidWishDir = glm::vec3(0.0f, 0.0f, -1.0f);
    m_CardinalDir = CardinalDir::Forward;
    m_AnimSpeed = WalkSpeed;
    m_LatchedPivotBlend = glm::vec2(0.0f, WalkSpeed);
    m_PivotBlendLocked = false;
    m_StopGraceTimer = 0.0f;
    m_MoveSustainTimer = 0.0f;
    m_StopBlendParam = glm::vec2(0.0f, WalkSpeed);
    m_PrevPosition = glm::vec3(0.0f);
    m_HasPrevPosition = false;
    m_WasMoving = false;

    m_TurnInPlaceDir = 0;
    m_TurnPulseTimer = 0.0f;
    m_TurnInPlaceTimer = 0.0f;
    m_TurnStartYaw = 0.0f;
    m_TurnTargetYaw = 0.0f;
    m_TurnActive = false;
    m_TurnStateEntered = false;
    m_LastCameraYawDeg = 0.0f;

    m_IdleTimer = 0.0f;
    m_IdleBreakPulseTimer = 0.0f;
    m_NextIdleBreak = 1;
    m_ActiveIdleBreak = 0;

    m_WasGrounded = true;
    m_PendingJumpRecovery = false;
    m_AirTime = 0.0f;
    m_PeakDownwardSpeed = 0.0f;
    m_LeftFoot = FootPlantTracker{};
    m_RightFoot = FootPlantTracker{};
    m_FootBonesResolved = false;
    m_GlobalFootstepCooldown = 0.0f;
    m_FootstepSuppressTimer = 0.0f;
    m_WeaponAssetsLoaded = false;
    m_WeaponStance = WeaponStance::Unarmed;
    m_IsADS = false;
    m_EffectiveADS = false;
    m_CrosshairBloomTimer = 0.0f;
    m_CameraDefaultsCaptured = false;
    m_ActiveUpperMontage = 0;

    m_PistolAmmo = { 12, 12, 72, 72 };
    m_RifleAmmo = { 30, 30, 120, 120 };
    m_FireCooldown = 0.0f;
    m_DryFireCooldown = 0.0f;
    m_ReloadTimer = 0.0f;
    m_IsReloading = false;
    m_ReloadStance = WeaponStance::Unarmed;
    m_RecoilAccumPitch = 0.0f;
    m_RngState = 0x5A17E3C1u;
    m_CombatFXInitialized = false;
    m_MuzzleFlashTimer = 0.0f;
    m_TracerCursor = 0;
    m_BulletDecalCursor = 0;

    m_OverlayMenuOpen = false;
    m_OverlayMenuHoldMode = false;
    m_RestoreCursorLockOnMenuClose = false;
    m_PendingOverlay = WeaponStance::Unarmed;
    m_WeaponWarmupTicks = 3;

    if (HasComponent<Kite::CharacterControllerComponent>()) {
        auto& ccc = GetComponent<Kite::CharacterControllerComponent>();
        ccc.WalkSpeed = WalkSpeed;
        ccc.RunSpeed = JogSpeed;
        ccc.TurnSmoothing = TurnSpeed;
        ccc.OrientRotationToMovement = false;
    }
    if (!HasComponent<Kite::PawnControlInputComponent>()) {
        auto& pawn = GetEntity().AddComponent<Kite::PawnControlInputComponent>();
        pawn.ControlEulerDeg = { -14.0f, 0.0f, 0.0f };
    }
    if (HasComponent<Kite::AnimatorComponent>()) {
        auto& anim = GetComponent<Kite::AnimatorComponent>();
        anim.Playing = true;
        anim.PlaybackSpeed = 1.0f;
        anim.SetFloat("Speed", 0.0f);
        anim.SetFloat("ForwardSpeed", 0.0f);
        anim.SetFloat("StrafeSpeed", 0.0f);
        anim.SetFloat("StopStrafeSpeed", 0.0f);
        anim.SetFloat("StopForwardSpeed", WalkSpeed);
        anim.SetFloat("StopDistance", 0.0f);
        anim.SetFloat("PivotDistance", 0.0f);
        anim.SetFloat("MoveDistanceDelta", 0.0f);
        anim.SetBool("IsMoving", false);
        anim.SetBool("IsPivoting", false);
        anim.SetBool("IsCrouching", false);
        anim.SetInt("TurnInPlaceDir", 0);
        anim.SetInt("IdleBreakIndex", 0);
        anim.SetFloat("LandRecoveryAlpha", 0.85f);
        anim.SetFloat("AimYaw", 0.0f);
        anim.SetFloat("AimPitch", 0.0f);
        anim.SetFloat("AimOffsetAlpha", 1.0f);
        anim.SetBool("IsADS", false);
    }

    EnsureWeaponAssetsLoaded();
    EnsureCombatFXPool();
    SyncWeaponVisuals();
    RegisterPoseMenuActions();
    SyncPoseMenuUI();
    KITE_INFO("LyraControlScript ready: WASD move, Shift jog, C crouch, Space jump, Click/RMB/Q/E camera, Tab strafe, Hold B / M overlay menu (+Scroll), 1 Unarmed, 2 Pistol, 3 Rifle, F/LMB fire, R reload, V melee, X grenade, G ADS, H hitreact, F1 FootIK(ON), F2 Warping(OFF), F3 LookAtIK(OFF), F4 AimOffset(ON), P showcase, O/-/=/0 speed");
}

void LyraControlScript::OnDestroy() {
    DestroyCombatFXPool();
    UnregisterUIActions();
}

void LyraControlScript::ResetWeaponReload() {
    m_IsReloading = false;
    m_ReloadTimer = 0.0f;
    m_ReloadStance = WeaponStance::Unarmed;
}

void LyraControlScript::SetWeaponStance(WeaponStance stance, bool playEquipMontage) {
    EnsureWeaponAssetsLoaded();
    if (m_WeaponStance == stance) {
        return;
    }

    auto resetTurnOnStanceSwitch = [&]() {
        m_TurnActive = false;
        m_TurnStateEntered = false;
        m_TurnInPlaceDir = 0;
        m_TurnPulseTimer = 0.0f;
        m_TurnInPlaceTimer = 0.0f;
    };

    ResetWeaponReload();
    m_FireCooldown = 0.12f;

    if (stance == WeaponStance::Unarmed) {
        UnlinkAnimLayer("WeaponLocomotion", 0.20f);
        m_WeaponStance = WeaponStance::Unarmed;
        m_IsADS = false;
        m_EffectiveADS = false;
        m_CrosshairBloomTimer = 0.0f;
        resetTurnOnStanceSwitch();
        SyncWeaponVisuals();
        KITE_INFO("LyraControlScript: Stance = Unarmed");
        return;
    }

    if (stance == WeaponStance::Pistol) {
        if (!m_PistolLayerProgram) {
            return;
        }
        std::string linkDiag;
        if (LinkAnimLayer("WeaponLocomotion", m_PistolLayerProgram, 0.18f, &linkDiag)) {
            m_WeaponStance = WeaponStance::Pistol;
            resetTurnOnStanceSwitch();
            SyncWeaponVisuals();
            if (playEquipMontage && m_MtgPistolEquip) {
                m_ActiveUpperMontage = MontagePlay(m_MtgPistolEquip);
            }
            KITE_INFO("LyraControlScript: Stance = Pistol (linked WeaponLocomotion)");
        } else {
            KITE_WARN("LyraControlScript: Failed linking Pistol layer: {}", linkDiag);
        }
        return;
    }

    if (stance == WeaponStance::Rifle) {
        if (!m_RifleLayerProgram) {
            return;
        }
        std::string linkDiag;
        if (LinkAnimLayer("WeaponLocomotion", m_RifleLayerProgram, 0.18f, &linkDiag)) {
            m_WeaponStance = WeaponStance::Rifle;
            resetTurnOnStanceSwitch();
            SyncWeaponVisuals();
            if (playEquipMontage && m_MtgRifleEquip) {
                m_ActiveUpperMontage = MontagePlay(m_MtgRifleEquip);
            }
            KITE_INFO("LyraControlScript: Stance = Rifle (linked WeaponLocomotion)");
        } else {
            KITE_WARN("LyraControlScript: Failed linking Rifle layer: {}", linkDiag);
        }
    }
}

Kite::Entity LyraControlScript::FindWeaponEntity(const char* tag) const {
    auto* sceneData = GetEntity().GetSceneData();
    if (!sceneData || !tag) {
        return {};
    }
    auto& registry = sceneData->GetRegistry();
    for (auto ent : registry.view<Kite::TagComponent>()) {
        if (registry.get<Kite::TagComponent>(ent).Tag == tag) {
            return Kite::Entity(ent, sceneData);
        }
    }
    return {};
}

void LyraControlScript::SyncWeaponVisuals() {
    const bool warmingUp = (m_WeaponWarmupTicks > 0 && m_WeaponStance == WeaponStance::Unarmed);
    auto setWeaponState = [&](const char* tag, bool equipped) {
        Kite::Entity weapon = FindWeaponEntity(tag);
        if (!weapon) {
            return;
        }
        const bool visible = equipped || warmingUp;
        if (weapon.HasComponent<Kite::SkeletalMeshComponent>()) {
            auto& smc = weapon.GetComponent<Kite::SkeletalMeshComponent>();
            smc.Visible = visible;
            smc.CastShadows = !warmingUp;
        }
        if (weapon.HasComponent<Kite::AnimatorComponent>()) {
            weapon.GetComponent<Kite::AnimatorComponent>().Playing = visible;
        }
        if (weapon.HasComponent<Kite::BoneSocketComponent>()) {
            weapon.GetComponent<Kite::BoneSocketComponent>().AttachmentOffsetScale =
                warmingUp ? glm::vec3(0.0001f) : glm::vec3(1.0f);
        }
    };
    setWeaponState("Weapon_Pistol", m_WeaponStance == WeaponStance::Pistol);
    setWeaponState("Weapon_Rifle", m_WeaponStance == WeaponStance::Rifle);
}

void LyraControlScript::TriggerActiveWeaponAnim(const char* triggerName) {
    if (!triggerName || m_WeaponStance == WeaponStance::Unarmed) {
        return;
    }
    const char* tag = (m_WeaponStance == WeaponStance::Rifle) ? "Weapon_Rifle" : "Weapon_Pistol";
    Kite::Entity weapon = FindWeaponEntity(tag);
    if (weapon && weapon.HasComponent<Kite::AnimatorComponent>()) {
        weapon.GetComponent<Kite::AnimatorComponent>().SetTrigger(triggerName);
    }
}

void LyraControlScript::OpenOverlayMenu(bool holdMode) {
    if (m_OverlayMenuOpen) {
        return;
    }
    m_OverlayMenuOpen = true;
    m_OverlayMenuHoldMode = holdMode;
    m_PendingOverlay = m_WeaponStance;
    m_RestoreCursorLockOnMenuClose = (Kite::Input::GetCursorMode() == Kite::CursorMode::Locked);
    if (m_RestoreCursorLockOnMenuClose) {
        Kite::Input::SetCursorMode(Kite::CursorMode::Normal);
        Kite::Input::ResetMouseDeltaSuppression();
    }
    Kite::Input::SetMouseScrollY(0.0f);
    KITE_INFO("LyraControlScript: Overlay Menu opened ({})", holdMode ? "Hold B" : "Pinned M");
}

void LyraControlScript::CloseOverlayMenu(bool commitPendingOverlay) {
    if (!m_OverlayMenuOpen) {
        return;
    }
    const WeaponStance targetOverlay = m_PendingOverlay;
    m_OverlayMenuOpen = false;
    m_OverlayMenuHoldMode = false;

    if (commitPendingOverlay && targetOverlay != m_WeaponStance) {
        SetWeaponStance(targetOverlay, true);
    }

    if (m_RestoreCursorLockOnMenuClose) {
        m_RestoreCursorLockOnMenuClose = false;
        Kite::Input::SetCursorMode(Kite::CursorMode::Locked);
        Kite::Input::ResetMouseDeltaSuppression();
    }
    Kite::Input::SetMouseScrollY(0.0f);
    KITE_INFO("LyraControlScript: Overlay Menu closed");
}

void LyraControlScript::CyclePendingOverlay(int delta) {
    const int count = 3;
    const int cur = static_cast<int>(m_PendingOverlay);
    const int next = ((cur + delta) % count + count) % count;
    m_PendingOverlay = static_cast<WeaponStance>(next);
    if (!m_OverlayMenuHoldMode) {
        SetWeaponStance(m_PendingOverlay, true);
    }
}

namespace {

    glm::quat QuatFromForwardZ(const glm::vec3& dir) {
        const float len = glm::length(dir);
        if (len < 1e-5f) {
            return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        }
        const glm::vec3 d = dir / len;
        const glm::vec3 up = (std::abs(d.y) > 0.98f) ? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(0.0f, 1.0f, 0.0f);
        return glm::normalize(glm::quatLookAt(-d, up));
    }

    // Rotate local +Y (default VFX cone emission axis) onto world upDir.
    glm::quat QuatFromUpY(const glm::vec3& upDir) {
        const float len = glm::length(upDir);
        if (len < 1e-5f) {
            return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        }
        const glm::vec3 yAxis = upDir / len;
        const glm::vec3 ref = (std::abs(yAxis.y) > 0.98f) ? glm::vec3(1.0f, 0.0f, 0.0f) : glm::vec3(0.0f, 1.0f, 0.0f);
        const glm::vec3 xAxis = glm::normalize(glm::cross(ref, yAxis));
        const glm::vec3 zAxis = glm::normalize(glm::cross(xAxis, yAxis));
        return glm::normalize(glm::quat_cast(glm::mat3(xAxis, yAxis, zAxis)));
    }

    void SetFXEntityVisible(Kite::Entity ent, bool visible, const glm::vec3& activeScale) {
        if (!ent) {
            return;
        }
        if (ent.HasComponent<Kite::EntityStateComponent>()) {
            auto& es = ent.GetComponent<Kite::EntityStateComponent>();
            es.VisibleSelf = visible;
            es.VisibleInHierarchy = visible;
        }
        if (ent.HasComponent<Kite::TransformComponent>()) {
            auto& tc = ent.GetComponent<Kite::TransformComponent>();
            tc.Scale = visible ? activeScale : glm::vec3(0.0f);
            ++tc.TransformEpoch;
        }
    }

    void ConfigureFXMeshEntity(Kite::Entity ent,
                               const char* meshPath,
                               const glm::vec4& albedo,
                               const glm::vec3& emissionColor,
                               float emissionIntensity,
                               float roughness) {
        if (!ent) {
            return;
        }
        auto& mesh = ent.AddComponent<Kite::MeshInstance3D>(meshPath, 3, 1.0f, albedo, albedo);
        mesh.CastRTShadows = false;
        mesh.VisibleInRTReflections = false;
        mesh.RTParticipation = Kite::RTParticipationMode::ExcludeFromRT;
        mesh.ReceiveDecals = false;
        auto& mat = ent.AddComponent<Kite::MaterialComponent>();
        mat.AlbedoColor = albedo;
        mat.EmissionColor = emissionColor;
        mat.EmissionIntensity = emissionIntensity;
        mat.Roughness = roughness;
        mat.Metallic = 0.0f;
        // Leave RHIMaterialAsset null so SceneExtraction_Materials allocates it inside KiteEngine.dll.
        SetFXEntityVisible(ent, false, glm::vec3(1.0f));
    }

} // namespace

float LyraControlScript::NextRand01() {
    uint32_t x = m_RngState;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    m_RngState = (x == 0u) ? 0x5A17E3C1u : x;
    return static_cast<float>(x & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
}

float LyraControlScript::NextRandSigned() {
    return NextRand01() * 2.0f - 1.0f;
}

void LyraControlScript::EnsureCombatFXPool() {
    if (m_CombatFXInitialized) {
        return;
    }
    auto* sceneData = GetEntity().GetSceneData();
    if (!sceneData || !sceneData->CanMutate()) {
        return;
    }

    // Keep all pooled runtime helper entities grouped under one tidy parent in Hierarchy.
    m_FXRootEnt = sceneData->CreateEntity("_RuntimeFXPool");
    if (m_FXRootEnt && m_FXRootEnt.HasComponent<Kite::TransformComponent>()) {
        auto& rootTc = m_FXRootEnt.GetComponent<Kite::TransformComponent>();
        rootTc.Translation = glm::vec3(0.0f);
        rootTc.Rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        rootTc.Scale = glm::vec3(1.0f);
        ++rootTc.TransformEpoch;
    }

    // Unshadowed muzzle flash point light (visual flare + smoke are rendered via VFX_MuzzleFlash.kiteasset).
    m_MuzzleFlashEnt = sceneData->CreateEntity("FX_MuzzleLight");
    if (m_MuzzleFlashEnt) {
        auto& light = m_MuzzleFlashEnt.AddComponent<Kite::PointLightComponent>(
            glm::vec3(1.0f, 0.72f, 0.28f), 0.0f, 5.0f, 1.5f);
        light.Shadows.CastShadows = false;
        light.Intensity = 0.0f;
        SetFXEntityVisible(m_MuzzleFlashEnt, false, glm::vec3(1.0f));
        if (m_FXRootEnt) {
            m_MuzzleFlashEnt.SetParent(m_FXRootEnt, false);
        }
    }

    for (size_t i = 0; i < m_Tracers.size(); ++i) {
        auto& slot = m_Tracers[i];
        slot.Entity = sceneData->CreateEntity("FX_BulletTracer");
        if (slot.Entity) {
            ConfigureFXMeshEntity(
                slot.Entity,
                "builtin://cube",
                glm::vec4(1.0f, 0.94f, 0.62f, 1.0f),
                glm::vec3(1.0f, 0.78f, 0.28f),
                26.0f,
                0.2f);
            if (m_FXRootEnt) {
                slot.Entity.SetParent(m_FXRootEnt, false);
            }
        }
        slot.Active = false;
    }

    for (size_t i = 0; i < m_BulletDecals.size(); ++i) {
        Kite::Entity decalEnt = sceneData->CreateEntity("FX_BulletDecal");
        if (decalEnt) {
            auto& decal = decalEnt.AddComponent<Kite::DecalVolumeComponent>();
            decal.Enabled = false;
            decal.MaterialPath = "materials/M_Decal_BulletHole.kiteasset";
            decal.BoxExtents = glm::vec3(0.09f, 0.09f, 0.10f);
            decal.Priority = 10;
            decal.SortOrder = 10;
            decal.FadeDistance = 60.0f;
            decal.FadeRange = 10.0f;
            decal.Opacity = 0.95f;
            decal.OverrideRoughness = true;
            decal.RoughnessOverride = 0.92f;
            decal.AffectStaticMeshes = true;
            decal.AffectSkeletalMeshes = false;
            if (decalEnt.HasComponent<Kite::EntityStateComponent>()) {
                auto& es = decalEnt.GetComponent<Kite::EntityStateComponent>();
                es.VisibleSelf = false;
                es.VisibleInHierarchy = false;
            }
            if (m_FXRootEnt) {
                decalEnt.SetParent(m_FXRootEnt, false);
            }
        }
        m_BulletDecals[i] = decalEnt;
    }

    m_CombatFXInitialized = true;
}

void LyraControlScript::DestroyCombatFXPool() {
    auto* sceneData = GetEntity().GetSceneData();
    auto destroyIfValid = [&](Kite::Entity& ent) {
        if (ent && sceneData && sceneData->CanMutate()) {
            sceneData->DestroyEntity(ent);
        }
        ent = Kite::Entity{};
    };

    destroyIfValid(m_MuzzleFlashEnt);
    for (auto& slot : m_Tracers) {
        destroyIfValid(slot.Entity);
        slot.Active = false;
    }
    for (auto& decalEnt : m_BulletDecals) {
        destroyIfValid(decalEnt);
    }
    destroyIfValid(m_FXRootEnt);
    m_CombatFXInitialized = false;
    m_MuzzleFlashTimer = 0.0f;
}

glm::vec3 LyraControlScript::GetActiveMuzzleWorldPos(const glm::vec3& fallbackOrigin, const glm::vec3& aimDir) const {
    const glm::vec3 fallback = fallbackOrigin + aimDir * 0.45f;
    if (m_WeaponStance == WeaponStance::Unarmed) {
        return fallback;
    }
    const char* tag = (m_WeaponStance == WeaponStance::Rifle) ? "Weapon_Rifle" : "Weapon_Pistol";
    Kite::Entity weapon = FindWeaponEntity(tag);
    if (!weapon || !weapon.HasComponent<Kite::TransformComponent>() || !weapon.HasComponent<Kite::AnimatorComponent>()) {
        return fallback;
    }
    const auto& wAnim = weapon.GetComponent<Kite::AnimatorComponent>();
    if (!wAnim.AnimatorInstance) {
        return fallback;
    }
    const auto skel = wAnim.AnimatorInstance->GetSkeleton();
    if (!skel) {
        return fallback;
    }
    const int barrelIdx = skel->FindBoneIndex("Barrel");
    const auto& globalMats = wAnim.AnimatorInstance->GetGlobalMatrices();
    if (barrelIdx < 0 || static_cast<size_t>(barrelIdx) >= globalMats.size()) {
        return fallback;
    }
    const glm::mat4 weaponWorld = weapon.GetComponent<Kite::TransformComponent>().WorldMatrix;
    const glm::vec3 muzzlePos = glm::vec3(weaponWorld * globalMats[barrelIdx][3]);
    const float maxDist = 2.5f;
    if (!std::isfinite(muzzlePos.x) || !std::isfinite(muzzlePos.y) || !std::isfinite(muzzlePos.z)) {
        return fallback;
    }
    if (HasComponent<Kite::TransformComponent>()) {
        const glm::vec3 charPos = GetComponent<Kite::TransformComponent>().Translation;
        if (glm::length(muzzlePos - charPos) > maxDist) {
            return fallback;
        }
    }
    return muzzlePos;
}

void LyraControlScript::TriggerMuzzleFlash(const glm::vec3& muzzlePos, const glm::vec3& shotDir) {
    if (!m_CombatFXInitialized) {
        return;
    }
    const bool isRifle = (m_WeaponStance == WeaponStance::Rifle);
    m_MuzzleFlashTimer = m_MuzzleFlashDuration;
    if (m_MuzzleFlashEnt && m_MuzzleFlashEnt.HasComponent<Kite::TransformComponent>()) {
        auto& tc = m_MuzzleFlashEnt.GetComponent<Kite::TransformComponent>();
        tc.Translation = muzzlePos;
        SetFXEntityVisible(m_MuzzleFlashEnt, true, glm::vec3(1.0f));
        if (m_MuzzleFlashEnt.HasComponent<Kite::PointLightComponent>()) {
            m_MuzzleFlashEnt.GetComponent<Kite::PointLightComponent>().Intensity =
                isRifle ? 11.0f : 8.5f;
        }
    }

    if (auto* sceneData = GetEntity().GetSceneData()) {
        if (auto* rtScene = sceneData->GetRuntimeScene()) {
            const uint32_t seed = 1u + static_cast<uint32_t>(NextRand01() * 1000000.0f);
            rtScene->GetVFXSystem().SpawnTransientEffectByAsset(
                Kite::UUID(0),
                "vfx/VFX_MuzzleFlash.kiteasset",
                muzzlePos,
                QuatFromUpY(shotDir),
                glm::vec3(isRifle ? 1.15f : 0.85f),
                10,
                seed,
                rtScene->GetPhysicsScene());
        }
    }
}

void LyraControlScript::SpawnBulletTracer(const glm::vec3& start, const glm::vec3& end, float speed, float length) {
    if (!m_CombatFXInitialized) {
        return;
    }
    const glm::vec3 delta = end - start;
    const float totalDist = glm::length(delta);
    if (totalDist < 0.08f) {
        return;
    }
    auto& slot = m_Tracers[m_TracerCursor];
    m_TracerCursor = (m_TracerCursor + 1) % m_Tracers.size();

    slot.Start = start;
    slot.Dir = delta / totalDist;
    slot.TotalDist = totalDist;
    slot.Traveled = 0.0f;
    slot.Speed = speed;
    slot.Length = std::min(length, totalDist);
    slot.Active = true;

    if (slot.Entity && slot.Entity.HasComponent<Kite::TransformComponent>()) {
        auto& tc = slot.Entity.GetComponent<Kite::TransformComponent>();
        const float initialLen = std::min(slot.Length, std::max(0.35f, slot.TotalDist * 0.25f));
        slot.Traveled = initialLen;
        tc.Translation = slot.Start + slot.Dir * (0.5f * initialLen);
        tc.Rotation = QuatFromForwardZ(slot.Dir);
        SetFXEntityVisible(slot.Entity, true, glm::vec3(0.015f, 0.015f, initialLen));
    }
}

void LyraControlScript::SpawnImpactEffects(const glm::vec3& hitPos,
                                           const glm::vec3& hitNormal,
                                           const glm::vec3& shotDir,
                                           bool isRifle) {
    if (!m_CombatFXInitialized) {
        return;
    }
    const float nLen = glm::length(hitNormal);
    const glm::vec3 n = (nLen > 1e-4f) ? (hitNormal / nLen) : -shotDir;

    // Deferred decal projection ring buffer (native KiteEngine DecalVolumeComponent)
    Kite::Entity decalEnt = m_BulletDecals[m_BulletDecalCursor];
    m_BulletDecalCursor = (m_BulletDecalCursor + 1) % m_BulletDecals.size();
    if (decalEnt) {
        const float markRadius = isRifle ? 0.055f : 0.042f;
        const float randomRoll = NextRand01() * 6.2831853f;
        Kite::DecalProjectionHelper::ApplyToEntity(
            decalEnt,
            hitPos,
            n,
            glm::vec3(markRadius, markRadius, 0.06f),
            0.0f,
            glm::vec3(0.0f, 1.0f, 0.0f),
            randomRoll);
        if (decalEnt.HasComponent<Kite::DecalVolumeComponent>()) {
            decalEnt.GetComponent<Kite::DecalVolumeComponent>().Enabled = true;
        }
        if (decalEnt.HasComponent<Kite::EntityStateComponent>()) {
            auto& es = decalEnt.GetComponent<Kite::EntityStateComponent>();
            es.VisibleSelf = true;
            es.VisibleInHierarchy = true;
        }
    }

    // Native transient particle burst (sparks + dust puff, 0 Hierarchy entities)
    if (auto* sceneData = GetEntity().GetSceneData()) {
        if (auto* rtScene = sceneData->GetRuntimeScene()) {
            const uint32_t seed = 1u + static_cast<uint32_t>(NextRand01() * 1000000.0f);
            rtScene->GetVFXSystem().SpawnTransientEffectByAsset(
                Kite::UUID(0),
                "vfx/VFX_ImpactSparks.kiteasset",
                hitPos + n * 0.015f,
                QuatFromUpY(n),
                glm::vec3(isRifle ? 1.15f : 0.90f),
                10,
                seed,
                rtScene->GetPhysicsScene());
        }
    }
}

void LyraControlScript::UpdateCombatFX(float dt) {
    if (!m_CombatFXInitialized) {
        return;
    }

    // Muzzle flash point light fade & follow barrel
    if (m_MuzzleFlashTimer > 0.0f) {
        m_MuzzleFlashTimer = std::max(0.0f, m_MuzzleFlashTimer - dt);
        if (m_MuzzleFlashEnt && m_MuzzleFlashEnt.HasComponent<Kite::TransformComponent>()) {
            const float t = m_MuzzleFlashTimer / std::max(0.001f, m_MuzzleFlashDuration);
            auto& tc = m_MuzzleFlashEnt.GetComponent<Kite::TransformComponent>();
            tc.Translation = GetActiveMuzzleWorldPos(m_LastAimOrigin, m_LastCamRayDir);
            const bool active = (m_MuzzleFlashTimer > 0.0f);
            SetFXEntityVisible(m_MuzzleFlashEnt, active, glm::vec3(1.0f));
            if (m_MuzzleFlashEnt.HasComponent<Kite::PointLightComponent>()) {
                const float baseIntensity = (m_WeaponStance == WeaponStance::Rifle) ? 11.0f : 8.5f;
                m_MuzzleFlashEnt.GetComponent<Kite::PointLightComponent>().Intensity = baseIntensity * t;
            }
        }
    }

    // Active tracers
    for (auto& slot : m_Tracers) {
        if (!slot.Active) {
            continue;
        }
        slot.Traveled += slot.Speed * dt;
        if (slot.Traveled >= slot.TotalDist) {
            slot.Active = false;
            SetFXEntityVisible(slot.Entity, false, glm::vec3(0.0f));
            continue;
        }
        const float visLen = std::min(slot.Length, slot.Traveled);
        if (slot.Entity && slot.Entity.HasComponent<Kite::TransformComponent>()) {
            auto& tc = slot.Entity.GetComponent<Kite::TransformComponent>();
            tc.Translation = slot.Start + slot.Dir * (slot.Traveled - 0.5f * visLen);
            tc.Rotation = QuatFromForwardZ(slot.Dir);
            SetFXEntityVisible(slot.Entity, true, glm::vec3(0.015f, 0.015f, visLen));
        }
    }
}

void LyraControlScript::ExecuteWeaponShot(const glm::vec3& camPos,
                                          const glm::vec3& camRayDir,
                                          const glm::vec3& aimOrigin,
                                          Kite::PawnControlInputComponent& pawn) {
    if (m_WeaponStance == WeaponStance::Unarmed || m_IsReloading) {
        return;
    }

    const bool isRifle = (m_WeaponStance == WeaponStance::Rifle);
    WeaponAmmoState& ammo = isRifle ? m_RifleAmmo : m_PistolAmmo;
    const glm::vec3 muzzlePos = GetActiveMuzzleWorldPos(aimOrigin, camRayDir);

    if (ammo.Mag <= 0) {
        if (m_DryFireCooldown <= 0.0f) {
            PlaySoundCue(isRifle ? "audio/cues/SC_Rifle_DryFire.kiteasset"
                                 : "audio/cues/SC_Pistol_DryFire.kiteasset",
                         muzzlePos, 1.0f, 1.0f);
            m_DryFireCooldown = 0.25f;
            if (ammo.Reserve > 0) {
                TriggerReload(false);
            }
        }
        return;
    }

    --ammo.Mag;
    m_FireCooldown = isRifle ? 0.10f : 0.20f;
    m_CrosshairBloomTimer = 0.12f;

    const auto& mtg = isRifle ? m_MtgRifleFire : m_MtgPistolFire;
    if (mtg) {
        m_ActiveUpperMontage = MontagePlay(mtg);
    }
    TriggerActiveWeaponAnim("Fire");

    const float maxRange = 150.0f;
    glm::vec3 targetPoint = camPos + camRayDir * maxRange;
    bool hasHit = false;
    Kite::RayCastHit finalHit{};
    Kite::PhysicsScene* physScene = nullptr;
    Kite::BodyID selfBodyID{};
    if (HasComponent<Kite::CharacterControllerComponent>()) {
        const auto& ccc = GetComponent<Kite::CharacterControllerComponent>();
        if (ccc.RuntimeController) {
            selfBodyID = ccc.RuntimeController->GetInnerBodyID();
        }
    }

    if (auto* sceneData = GetEntity().GetSceneData()) {
        if (auto* rtScene = sceneData->GetRuntimeScene()) {
            physScene = rtScene->GetPhysicsScene();
        }
    }

    if (physScene) {
        const glm::vec3 charPos = HasComponent<Kite::TransformComponent>()
            ? GetComponent<Kite::TransformComponent>().Translation
            : aimOrigin;
        const float distToCharPlane = glm::dot(charPos - camPos, camRayDir);
        const float rayStartOffset = std::max(0.0f, distToCharPlane + 0.45f);
        const glm::vec3 rayStart = camPos + camRayDir * rayStartOffset;

        Kite::PhysicsQueryFilter filter{};
        filter.TriggerMode = Kite::QueryTriggerMode::Ignore;
        Kite::RayCastHit primaryHit{};
        if (physScene->CastRay(rayStart, camRayDir, maxRange, primaryHit, filter)) {
            if (primaryHit.HitBodyID != selfBodyID) {
                targetPoint = primaryHit.Position;
                finalHit = primaryHit;
                hasHit = true;
            }
        }
    }

    const glm::vec3 shotVec = targetPoint - muzzlePos;
    const float shotDist = glm::length(shotVec);
    const glm::vec3 shotDir = (shotDist > 1e-4f) ? (shotVec / shotDist) : camRayDir;

    // Secondary obstruction ray from muzzle to converged crosshair point
    if (physScene && shotDist > 0.35f) {
        Kite::PhysicsQueryFilter filter{};
        filter.TriggerMode = Kite::QueryTriggerMode::Ignore;
        Kite::RayCastHit muzzleHit{};
        const glm::vec3 muzzleRayStart = muzzlePos + shotDir * 0.08f;
        const float checkDist = std::max(0.05f, shotDist - 0.10f);
        if (physScene->CastRay(muzzleRayStart, shotDir, checkDist, muzzleHit, filter)) {
            if (muzzleHit.HitBodyID != selfBodyID && muzzleHit.Distance > 0.18f) {
                targetPoint = muzzleHit.Position;
                finalHit = muzzleHit;
                hasHit = true;
            }
        }
    }

    const float hitImpulse = isRifle ? 24.0f : 16.0f;
    if (hasHit) {
        if (physScene) {
            physScene->AddImpulseAtPosition(finalHit.HitBodyID, shotDir * hitImpulse, finalHit.Position);
        }
        SpawnImpactEffects(finalHit.Position, finalHit.Normal, shotDir, isRifle);
    }

    SpawnBulletTracer(muzzlePos, targetPoint, isRifle ? 190.0f : 150.0f, isRifle ? 2.6f : 1.8f);
    TriggerMuzzleFlash(muzzlePos, shotDir);

    // Camera recoil kick (gentle upward pitch + small yaw jitter)
    const float recoilPitch = isRifle ? 0.85f : 1.35f;
    const float recoilYaw = NextRandSigned() * (isRifle ? 0.45f : 0.35f);
    pawn.ControlEulerDeg.x = std::clamp(pawn.ControlEulerDeg.x + recoilPitch, -55.0f, 40.0f);
    pawn.ControlEulerDeg.y += recoilYaw;
    m_RecoilAccumPitch = std::min(m_RecoilAccumPitch + recoilPitch, 6.0f);

    // M61 3D layered SoundCue (also emits AI noise stimulus from cue's noiseRadius/noiseLoudness)
    PlaySoundCue(isRifle ? "audio/cues/SC_Rifle_Fire.kiteasset"
                         : "audio/cues/SC_Pistol_Fire.kiteasset",
                 muzzlePos, 1.0f, 1.0f);
}

void LyraControlScript::TriggerFire(bool autoEquipIfUnarmed) {
    EnsureWeaponAssetsLoaded();
    if (autoEquipIfUnarmed && m_WeaponStance == WeaponStance::Unarmed && m_PistolLayerProgram) {
        SetWeaponStance(WeaponStance::Pistol, false);
        m_PendingOverlay = m_WeaponStance;
    }
    if (m_WeaponStance == WeaponStance::Unarmed || !HasComponent<Kite::PawnControlInputComponent>()) {
        return;
    }
    auto& pawn = GetComponent<Kite::PawnControlInputComponent>();
    ExecuteWeaponShot(m_LastCamPos, m_LastCamRayDir, m_LastAimOrigin, pawn);
}

void LyraControlScript::TriggerReload(bool autoEquipIfUnarmed) {
    EnsureWeaponAssetsLoaded();
    if (autoEquipIfUnarmed && m_WeaponStance == WeaponStance::Unarmed && m_PistolLayerProgram) {
        SetWeaponStance(WeaponStance::Pistol, false);
        m_PendingOverlay = m_WeaponStance;
    }
    if (m_WeaponStance == WeaponStance::Unarmed || m_IsReloading) {
        return;
    }
    const bool isRifle = (m_WeaponStance == WeaponStance::Rifle);
    WeaponAmmoState& ammo = isRifle ? m_RifleAmmo : m_PistolAmmo;
    if (ammo.Mag >= ammo.MagSize) {
        return;
    }
    if (ammo.Reserve <= 0) {
        // Gym convenience: pressing R when completely dry refills reserve & magazine.
        ammo.Reserve = ammo.MaxReserve;
    }

    m_IsReloading = true;
    m_ReloadStance = m_WeaponStance;
    m_ReloadTimer = isRifle ? 1.75f : 1.35f;

    const auto& mtg = isRifle ? m_MtgRifleReload : m_MtgPistolReload;
    if (mtg) {
        m_ActiveUpperMontage = MontagePlay(mtg);
    }
    TriggerActiveWeaponAnim("Reload");
    const glm::vec3 muzzlePos = GetActiveMuzzleWorldPos(m_LastAimOrigin, m_LastCamRayDir);
    PlaySoundCue(isRifle ? "audio/cues/SC_Rifle_ReloadOut.kiteasset"
                         : "audio/cues/SC_Pistol_ReloadOut.kiteasset",
                 muzzlePos, 1.0f, 1.0f);
}

void LyraControlScript::TriggerMelee(bool autoEquipIfUnarmed) {
    EnsureWeaponAssetsLoaded();
    if (autoEquipIfUnarmed && m_WeaponStance == WeaponStance::Unarmed && m_PistolLayerProgram) {
        SetWeaponStance(WeaponStance::Pistol, false);
        m_PendingOverlay = m_WeaponStance;
    }
    const auto& mtg = (m_WeaponStance == WeaponStance::Rifle) ? m_MtgRifleMelee
                    : (m_WeaponStance == WeaponStance::Pistol) ? m_MtgPistolMelee
                    : std::shared_ptr<const Kite::CompiledMontage>{};
    if (mtg) {
        m_ActiveUpperMontage = MontagePlay(mtg);
    }
}

void LyraControlScript::TriggerGrenade(bool autoEquipRifle) {
    EnsureWeaponAssetsLoaded();
    if (autoEquipRifle && m_WeaponStance != WeaponStance::Rifle && m_RifleLayerProgram) {
        SetWeaponStance(WeaponStance::Rifle, false);
        m_PendingOverlay = m_WeaponStance;
    }
    if (m_WeaponStance == WeaponStance::Rifle && m_MtgRifleGrenadeToss) {
        m_ActiveUpperMontage = MontagePlay(m_MtgRifleGrenadeToss);
    }
}

void LyraControlScript::TriggerHitReact() {
    EnsureWeaponAssetsLoaded();
    if (m_MtgHitReact) {
        m_ActiveUpperMontage = MontagePlay(m_MtgHitReact);
    }
}

void LyraControlScript::ToggleCrouch() {
    m_IsCrouching = !m_IsCrouching;
    KITE_INFO("LyraControlScript: Crouch = {}", m_IsCrouching ? "ON" : "OFF");
}

void LyraControlScript::ToggleADS() {
    if (m_WeaponStance == WeaponStance::Unarmed) {
        return;
    }
    m_IsADS = !m_IsADS;
    KITE_INFO("LyraControlScript: ADS = {}", m_IsADS ? "ON" : "OFF");
}

void LyraControlScript::ToggleStrafe() {
    StrafeMode = !StrafeMode;
    KITE_INFO("LyraControlScript: StrafeMode = {}", StrafeMode ? "ON (Lyra TPS)" : "OFF (Orient-to-Move)");
}

void LyraControlScript::ToggleShowcase() {
    AutoShowcase = !AutoShowcase;
    m_ShowcaseTime = 0.0f;
    KITE_INFO("LyraControlScript: AutoShowcase = {}", AutoShowcase ? "ON" : "OFF");
}

void LyraControlScript::ToggleFootIK() {
    if (HasComponent<Kite::FootIKComponent>()) {
        m_FootIKUserEnabled = !m_FootIKUserEnabled;
        KITE_INFO("LyraControlScript: FootIK = {}", m_FootIKUserEnabled ? "ON" : "OFF");
    }
}

void LyraControlScript::ToggleAimOffset() {
    m_AimOffsetUserEnabled = !m_AimOffsetUserEnabled;
    KITE_INFO("LyraControlScript: AimOffset = {}", m_AimOffsetUserEnabled ? "ON" : "OFF");
}

void LyraControlScript::ToggleLookAtIK() {
    if (HasComponent<Kite::LookAtIKComponent>()) {
        auto& lk = GetComponent<Kite::LookAtIKComponent>();
        lk.Enabled = !lk.Enabled;
        KITE_INFO("LyraControlScript: LookAtIK = {}", lk.Enabled ? "ON" : "OFF");
    }
}

void LyraControlScript::RegisterPoseMenuActions() {
    UnregisterUIActions();
    RegisterUIAction("overlay.unarmed", [this]() {
        SetWeaponStance(WeaponStance::Unarmed, true);
        m_PendingOverlay = WeaponStance::Unarmed;
        CloseOverlayMenu(false);
        SyncPoseMenuUI();
    });
    RegisterUIAction("overlay.pistol", [this]() {
        SetWeaponStance(WeaponStance::Pistol, true);
        m_PendingOverlay = WeaponStance::Pistol;
        CloseOverlayMenu(false);
        SyncPoseMenuUI();
    });
    RegisterUIAction("overlay.rifle", [this]() {
        SetWeaponStance(WeaponStance::Rifle, true);
        m_PendingOverlay = WeaponStance::Rifle;
        CloseOverlayMenu(false);
        SyncPoseMenuUI();
    });
}

void LyraControlScript::SyncPoseMenuUI() {
    const WeaponStance highlight = m_OverlayMenuOpen ? m_PendingOverlay : m_WeaponStance;
    const char* overlayLabel = (m_WeaponStance == WeaponStance::Rifle) ? "Rifle"
                             : (m_WeaponStance == WeaponStance::Pistol) ? "Pistol"
                             : "Unarmed";

    SetUI("overlayMenuOpen", m_OverlayMenuOpen);
    SetUI("overlayLabel", std::string(overlayLabel));
    SetUI("selUnarmed", highlight == WeaponStance::Unarmed);
    SetUI("selPistol", highlight == WeaponStance::Pistol);
    SetUI("selRifle", highlight == WeaponStance::Rifle);
    SetUI("crosshairVisible", m_EffectiveADS);
    SetUI("crosshairTight", m_EffectiveADS && (m_CrosshairBloomTimer <= 0.0f));
    SetUI("crosshairBloom", m_EffectiveADS && (m_CrosshairBloomTimer > 0.0f));
    SetUI("crosshairFiring", m_CrosshairBloomTimer > 0.0f);

    const bool armed = (m_WeaponStance != WeaponStance::Unarmed);
    SetUI("ammoHudVisible", armed);
    if (armed) {
        const WeaponAmmoState& ammo = (m_WeaponStance == WeaponStance::Rifle) ? m_RifleAmmo : m_PistolAmmo;
        if (m_IsReloading) {
            SetUI("ammoText", std::string("RELOADING..."));
            SetUI("ammoLow", true);
        } else {
            const int lowThresh = std::max(3, ammo.MagSize / 4);
            SetUI("ammoText", std::to_string(ammo.Mag) + " / " + std::to_string(ammo.Reserve));
            SetUI("ammoLow", ammo.Mag <= lowThresh);
        }
    }
}

void LyraControlScript::UpdateADSCamera(float dt, bool aiming) {
    Kite::Entity boomEnt = FindWeaponEntity("CameraBoom");
    Kite::Entity camEnt = FindWeaponEntity("FollowCamera");
    if (!m_CameraDefaultsCaptured) {
        if (boomEnt && boomEnt.HasComponent<Kite::SpringArmComponent>()) {
            const auto& sa = boomEnt.GetComponent<Kite::SpringArmComponent>();
            m_BaseCameraLength = sa.TargetLength;
            m_BaseCameraSocketOffset = sa.SocketOffset;
        }
        if (camEnt && camEnt.HasComponent<Kite::CameraComponent>()) {
            m_BaseCameraFOV = camEnt.GetComponent<Kite::CameraComponent>().FOV;
        }
        m_CameraDefaultsCaptured = (bool)boomEnt || (bool)camEnt;
    }

    const float alpha = 1.0f - std::exp(-12.0f * std::max(0.0f, dt));
    if (boomEnt && boomEnt.HasComponent<Kite::SpringArmComponent>()) {
        auto& sa = boomEnt.GetComponent<Kite::SpringArmComponent>();
        const float targetLen = aiming ? 2.15f : m_BaseCameraLength;
        const glm::vec3 targetOffset = aiming
            ? glm::vec3(m_BaseCameraSocketOffset.x + 0.42f, m_BaseCameraSocketOffset.y, m_BaseCameraSocketOffset.z)
            : m_BaseCameraSocketOffset;
        sa.TargetLength = sa.TargetLength + (targetLen - sa.TargetLength) * alpha;
        sa.SocketOffset = sa.SocketOffset + (targetOffset - sa.SocketOffset) * alpha;
    }
    if (camEnt && camEnt.HasComponent<Kite::CameraComponent>()) {
        auto& cam = camEnt.GetComponent<Kite::CameraComponent>();
        const float targetFov = aiming ? 40.0f : m_BaseCameraFOV;
        cam.FOV = cam.FOV + (targetFov - cam.FOV) * alpha;
    }
}

namespace {

    struct CachedLyraWeaponAssets {
        std::filesystem::path ContentDir;
        std::string RigSignature;
        std::filesystem::file_time_type PistolControllerMtime{};
        std::filesystem::file_time_type RifleControllerMtime{};
        std::shared_ptr<const Kite::CompiledControllerProgram> PistolLayerProgram;
        std::shared_ptr<const Kite::CompiledMontage> MtgPistolFire;
        std::shared_ptr<const Kite::CompiledMontage> MtgPistolReload;
        std::shared_ptr<const Kite::CompiledMontage> MtgPistolEquip;
        std::shared_ptr<const Kite::CompiledMontage> MtgPistolMelee;
        std::shared_ptr<const Kite::CompiledControllerProgram> RifleLayerProgram;
        std::shared_ptr<const Kite::CompiledMontage> MtgRifleFire;
        std::shared_ptr<const Kite::CompiledMontage> MtgRifleReload;
        std::shared_ptr<const Kite::CompiledMontage> MtgRifleEquip;
        std::shared_ptr<const Kite::CompiledMontage> MtgRifleMelee;
        std::shared_ptr<const Kite::CompiledMontage> MtgRifleGrenadeToss;
        std::shared_ptr<const Kite::CompiledMontage> MtgHitReact;
    };

    CachedLyraWeaponAssets& GetWeaponAssetCache() {
        static CachedLyraWeaponAssets s_Cache;
        return s_Cache;
    }

} // namespace

void LyraControlScript::EnsureWeaponAssetsLoaded() {
    if (m_WeaponAssetsLoaded) {
        return;
    }
    if (!HasComponent<Kite::AnimatorComponent>()) {
        return;
    }
    auto& anim = GetComponent<Kite::AnimatorComponent>();
    if (!anim.AnimatorInstance) {
        return;
    }
    auto skel = anim.AnimatorInstance->GetSkeleton();
    if (!skel) {
        return;
    }

    std::filesystem::path contentDir = Kite::AssetManager::GetAssetDirectory();
    if (contentDir.empty() || !std::filesystem::exists(contentDir)) {
        contentDir = "Samples/LyraAniGym/Content";
    }
    if (!std::filesystem::exists(contentDir)) {
        return;
    }

    const std::filesystem::path pistolCtrlPath = contentDir / "characters/Lyra_Manny/Lyra_Manny_Pistol_Layer.kiteasset";
    const std::filesystem::path rifleCtrlPath = contentDir / "characters/Lyra_Manny/Lyra_Manny_Rifle_Layer.kiteasset";
    const std::string rigSig = Kite::SkeletonDefinition::ComputeSignature(skel->GetBones());
    std::error_code pMtimeEc, rMtimeEc;
    const auto pistolMtime = std::filesystem::last_write_time(pistolCtrlPath, pMtimeEc);
    const auto rifleMtime = std::filesystem::last_write_time(rifleCtrlPath, rMtimeEc);

    auto& cache = GetWeaponAssetCache();
    if (!pMtimeEc && !rMtimeEc && cache.PistolLayerProgram && cache.RifleLayerProgram &&
        cache.ContentDir == contentDir &&
        cache.RigSignature == rigSig &&
        cache.PistolControllerMtime == pistolMtime &&
        cache.RifleControllerMtime == rifleMtime) {
        m_PistolLayerProgram = cache.PistolLayerProgram;
        m_MtgPistolFire = cache.MtgPistolFire;
        m_MtgPistolReload = cache.MtgPistolReload;
        m_MtgPistolEquip = cache.MtgPistolEquip;
        m_MtgPistolMelee = cache.MtgPistolMelee;
        m_RifleLayerProgram = cache.RifleLayerProgram;
        m_MtgRifleFire = cache.MtgRifleFire;
        m_MtgRifleReload = cache.MtgRifleReload;
        m_MtgRifleEquip = cache.MtgRifleEquip;
        m_MtgRifleMelee = cache.MtgRifleMelee;
        m_MtgRifleGrenadeToss = cache.MtgRifleGrenadeToss;
        m_MtgHitReact = cache.MtgHitReact;
        m_WeaponAssetsLoaded = true;
        return;
    }

    auto loadControllerProgram = [&](const std::filesystem::path& path, const char* label)
        -> std::shared_ptr<const Kite::CompiledControllerProgram> {
        std::string err;
        auto prog = Kite::LoadCompiledControllerProgram(path.string(), skel, {}, &err);
        if (!prog) {
            KITE_WARN("LyraControlScript: Failed loading {} linked layer '{}': {}", label, path.string(), err);
        }
        return prog;
    };

    m_PistolLayerProgram = loadControllerProgram(pistolCtrlPath, "Pistol");
    m_RifleLayerProgram = loadControllerProgram(rifleCtrlPath, "Rifle");

    auto loadMontage = [&](const char* relPath) -> std::shared_ptr<const Kite::CompiledMontage> {
        const std::filesystem::path mtgPath = contentDir / relPath;
        std::string mErr;
        auto compiled = Kite::LoadAnimationMontageResource(mtgPath.string(), skel, {}, &mErr);
        if (!compiled) {
            KITE_WARN("LyraControlScript: Failed loading montage '{}': {}", mtgPath.string(), mErr);
        }
        return compiled;
    };

    m_MtgPistolFire = loadMontage("characters/Lyra_Manny/montages/MTG_Pistol_Fire.kiteasset");
    m_MtgPistolReload = loadMontage("characters/Lyra_Manny/montages/MTG_Pistol_Reload.kiteasset");
    m_MtgPistolEquip = loadMontage("characters/Lyra_Manny/montages/MTG_Pistol_Equip.kiteasset");
    m_MtgPistolMelee = loadMontage("characters/Lyra_Manny/montages/MTG_Pistol_Melee.kiteasset");
    m_MtgRifleFire = loadMontage("characters/Lyra_Manny/montages/MTG_Rifle_Fire.kiteasset");
    m_MtgRifleReload = loadMontage("characters/Lyra_Manny/montages/MTG_Rifle_Reload.kiteasset");
    m_MtgRifleEquip = loadMontage("characters/Lyra_Manny/montages/MTG_Rifle_Equip.kiteasset");
    m_MtgRifleMelee = loadMontage("characters/Lyra_Manny/montages/MTG_Rifle_Melee.kiteasset");
    m_MtgRifleGrenadeToss = loadMontage("characters/Lyra_Manny/montages/MTG_Rifle_GrenadeToss.kiteasset");
    m_MtgHitReact = loadMontage("characters/Lyra_Manny/montages/MTG_HitReact_Front.kiteasset");

    if (m_PistolLayerProgram || m_RifleLayerProgram) {
        cache.ContentDir = contentDir;
        cache.RigSignature = rigSig;
        cache.PistolControllerMtime = pMtimeEc ? std::filesystem::file_time_type{} : pistolMtime;
        cache.RifleControllerMtime = rMtimeEc ? std::filesystem::file_time_type{} : rifleMtime;
        cache.PistolLayerProgram = m_PistolLayerProgram;
        cache.MtgPistolFire = m_MtgPistolFire;
        cache.MtgPistolReload = m_MtgPistolReload;
        cache.MtgPistolEquip = m_MtgPistolEquip;
        cache.MtgPistolMelee = m_MtgPistolMelee;
        cache.RifleLayerProgram = m_RifleLayerProgram;
        cache.MtgRifleFire = m_MtgRifleFire;
        cache.MtgRifleReload = m_MtgRifleReload;
        cache.MtgRifleEquip = m_MtgRifleEquip;
        cache.MtgRifleMelee = m_MtgRifleMelee;
        cache.MtgRifleGrenadeToss = m_MtgRifleGrenadeToss;
        cache.MtgHitReact = m_MtgHitReact;
    }

    m_WeaponAssetsLoaded = true;
    KITE_INFO("LyraControlScript: Loaded linked layers Pistol({}) / Rifle({}) & combat montages",
              m_PistolLayerProgram ? "OK" : "MISSING",
              m_RifleLayerProgram ? "OK" : "MISSING");
}

namespace {

    bool IsTurnStateName(const std::string& name) {
        return name == "TurnLeft90" || name == "TurnRight90" ||
               name == "TurnLeft180" || name == "TurnRight180" ||
               name == "CrouchTurnLeft90" || name == "CrouchTurnRight90" ||
               name == "CrouchTurnLeft180" || name == "CrouchTurnRight180";
    }

    bool IsInAirStateName(const std::string& name) {
        return name == "JumpStart" || name == "JumpStartLoop" ||
               name == "JumpApex" || name == "FallLoop" || name == "Land";
    }

} // namespace

std::string LyraControlScript::GetActiveLocomotionStateName() const {
    if (!HasComponent<Kite::AnimatorComponent>()) {
        return {};
    }
    const auto& anim = GetComponent<Kite::AnimatorComponent>();
    if (!anim.AnimatorInstance) {
        return {};
    }
    if (m_WeaponStance != WeaponStance::Unarmed && anim.AnimatorInstance->IsLayerLinked("WeaponLocomotion")) {
        const std::string linkedState = anim.AnimatorInstance->GetLinkedLayerCurrentStateName("WeaponLocomotion");
        if (!linkedState.empty()) {
            return linkedState;
        }
    }
    return anim.AnimatorInstance->GetCurrentStateName();
}

bool LyraControlScript::CompleteTurnSnapIfNeeded() {
    if (!HasComponent<Kite::AnimatorComponent>() || !HasComponent<Kite::TransformComponent>()) {
        return false;
    }
    auto& anim = GetComponent<Kite::AnimatorComponent>();
    if (!anim.AnimatorInstance) {
        return false;
    }

    const std::string activeAnimState = GetActiveLocomotionStateName();
    const bool inTurnAnimState = IsTurnStateName(activeAnimState);
    if (inTurnAnimState) {
        m_TurnStateEntered = true;
        m_TurnPulseTimer = 0.0f;
        return false;
    }

    if (m_TurnActive && m_TurnStateEntered) {
        bool snapped = false;
        if (activeAnimState == "Idle" || activeAnimState == "CrouchIdle" || activeAnimState == "IdleADS") {
            auto& tc = GetComponent<Kite::TransformComponent>();
            const float faceYaw = m_TurnTargetYaw - glm::radians(MeshForwardYawOffsetDeg);
            m_DesiredFaceDir = glm::vec3(std::sin(faceYaw), 0.0f, std::cos(faceYaw));
            tc.Rotation = glm::normalize(glm::angleAxis(m_TurnTargetYaw, glm::vec3(0.0f, 1.0f, 0.0f)));
            if (HasComponent<Kite::CharacterControllerComponent>()) {
                auto& ccc = GetComponent<Kite::CharacterControllerComponent>();
                if (ccc.RuntimeController) {
                    ccc.RuntimeController->SetRotation(tc.Rotation);
                }
            }
            anim.CurrTickWorldTransform = tc.GetTransform();
            // Flush transform history and pose history so presentation cuts atomically to (newYaw, Idle root=0)
            // with zero 1-frame backwards flicker and zero TAA velocity smear.
            NotifyTransformDiscontinuity();
            snapped = true;
        }
        m_TurnActive = false;
        m_TurnStateEntered = false;
        m_TurnInPlaceDir = 0;
        m_TurnPulseTimer = 0.0f;
        m_TurnInPlaceTimer = 0.0f;
        return snapped;
    }

    if (m_TurnActive && !m_TurnStateEntered && m_TurnPulseTimer <= 0.0f) {
        m_TurnActive = false;
        m_TurnInPlaceDir = 0;
        m_TurnInPlaceTimer = 0.0f;
    }
    return false;
}

void LyraControlScript::TriggerPendingJumpRecoveryIfReady() {
    if (!m_PendingJumpRecovery) {
        return;
    }
    if (!HasComponent<Kite::CharacterControllerComponent>() || !HasComponent<Kite::AnimatorComponent>()) {
        return;
    }
    const auto& ccc = GetComponent<Kite::CharacterControllerComponent>();
    if (!ccc.IsGrounded) {
        m_PendingJumpRecovery = false;
        return;
    }
    auto& anim = GetComponent<Kite::AnimatorComponent>();
    if (!anim.AnimatorInstance) {
        return;
    }
    const std::string activeAnimState = GetActiveLocomotionStateName();
    // Wait until the base FSM exits Land/InAir so Jump_RecoveryAdditive (relative to Idle_Ready)
    // does not double-stack on top of Land's already-bent arm/shoulder pose. Scale its weight down
    // while moving or crouching because Walk/Jog/Crouch clips already bend elbows and knees deeply.
    if (!activeAnimState.empty() && !IsInAirStateName(activeAnimState)) {
        const float horizSpeed = std::hypot(ccc.Velocity.x, ccc.Velocity.z);
        float recoveryAlpha = 0.85f;
        if (m_IsCrouching) {
            recoveryAlpha = 0.25f;
        } else if (horizSpeed >= 4.2f) {
            recoveryAlpha = 0.20f;
        } else if (horizSpeed >= 0.8f) {
            recoveryAlpha = 0.35f;
        }
        anim.SetFloat("LandRecoveryAlpha", recoveryAlpha);
        anim.PlayAction("JumpRecovery");
        m_PendingJumpRecovery = false;
    }
}

void LyraControlScript::OnLateUpdate(Kite::Timestep ts) {
    // Run right after ExecuteAnimationVFXPhase and before world-transform update / rendering so
    // Turn* -> Idle/Crouching snaps tc.Rotation on the exact same frame the root bone resets to 0,
    // and JumpRecovery fires on the exact frame Land transitions back into Locomotion.
    CompleteTurnSnapIfNeeded();
    TriggerPendingJumpRecoveryIfReady();
    UpdateFootstepAudio(std::clamp(ts.GetSeconds(), 0.0f, 0.1f));
}

void LyraControlScript::UpdateFootstepAudio(float dt) {
    if (dt <= 0.0f || m_AnimPaused) {
        return;
    }
    if (!HasComponent<Kite::AnimatorComponent>() ||
        !HasComponent<Kite::CharacterControllerComponent>() ||
        !HasComponent<Kite::TransformComponent>()) {
        return;
    }

    m_GlobalFootstepCooldown = std::max(0.0f, m_GlobalFootstepCooldown - dt);
    m_FootstepSuppressTimer = std::max(0.0f, m_FootstepSuppressTimer - dt);
    m_LeftFoot.Cooldown = std::max(0.0f, m_LeftFoot.Cooldown - dt);
    m_RightFoot.Cooldown = std::max(0.0f, m_RightFoot.Cooldown - dt);

    const auto& anim = GetComponent<Kite::AnimatorComponent>();
    if (!anim.AnimatorInstance) {
        return;
    }
    if (!m_FootBonesResolved) {
        const auto skel = anim.AnimatorInstance->GetSkeleton();
        if (!skel) {
            return;
        }
        m_LeftFoot.BoneIndex = skel->FindBoneIndex("ball_l");
        if (m_LeftFoot.BoneIndex < 0) {
            m_LeftFoot.BoneIndex = skel->FindBoneIndex("foot_l");
        }
        m_RightFoot.BoneIndex = skel->FindBoneIndex("ball_r");
        if (m_RightFoot.BoneIndex < 0) {
            m_RightFoot.BoneIndex = skel->FindBoneIndex("foot_r");
        }
        m_FootBonesResolved = (m_LeftFoot.BoneIndex >= 0 || m_RightFoot.BoneIndex >= 0);
        if (!m_FootBonesResolved) {
            return;
        }
    }

    const auto& globalMats = anim.AnimatorInstance->GetGlobalMatrices();
    const auto& ccc = GetComponent<Kite::CharacterControllerComponent>();
    const auto& tc = GetComponent<Kite::TransformComponent>();
    const float horizSpeed = std::hypot(ccc.Velocity.x, ccc.Velocity.z);
    const std::string activeState = GetActiveLocomotionStateName();
    const bool inTurn = IsTurnStateName(activeState);
    const bool canStep = ccc.IsGrounded && !IsInAirStateName(activeState) && (horizSpeed >= 0.25f || inTurn);

    float liftDelta = 0.050f;
    float volScale = 0.70f;
    float pitchScale = 1.00f;
    float perFootCd = 0.26f;
    if (m_IsCrouching) {
        liftDelta = 0.035f;
        volScale = 0.45f;
        pitchScale = 0.94f;
        perFootCd = 0.28f;
    } else if (inTurn) {
        liftDelta = 0.035f;
        volScale = 0.52f;
        pitchScale = 0.96f;
        perFootCd = 0.26f;
    } else if (horizSpeed >= 4.2f) {
        liftDelta = 0.055f;
        volScale = 0.95f;
        pitchScale = 1.04f;
        perFootCd = 0.20f;
    }

    auto processFoot = [&](FootPlantTracker& foot, const char* cuePath) {
        if (foot.BoneIndex < 0 || static_cast<size_t>(foot.BoneIndex) >= globalMats.size()) {
            return;
        }
        const glm::vec3 footLocal = glm::vec3(globalMats[foot.BoneIndex][3]);
        const float y = footLocal.y;
        if (!std::isfinite(y)) {
            return;
        }
        if (!foot.Initialized || !canStep) {
            foot.Initialized = true;
            foot.Armed = false;
            foot.PrevLocalY = y;
            foot.MinLocalY = y;
            foot.PeakLocalY = y;
            return;
        }

        foot.MinLocalY = std::min(foot.MinLocalY, y);
        if (!foot.Armed && (y - foot.MinLocalY) >= liftDelta) {
            foot.Armed = true;
            foot.PeakLocalY = y;
        }
        if (foot.Armed) {
            foot.PeakLocalY = std::max(foot.PeakLocalY, y);
        }

        if (foot.Armed && foot.Cooldown <= 0.0f && m_GlobalFootstepCooldown <= 0.0f && m_FootstepSuppressTimer <= 0.0f) {
            const bool touchedBaseline = (y <= foot.MinLocalY + 0.025f && y <= foot.PrevLocalY + 0.002f);
            const bool stairLocalMin = (y < foot.PeakLocalY - 0.030f && y > foot.PrevLocalY + 0.001f);
            if (touchedBaseline || stairLocalMin) {
                const glm::vec3 footWorld = glm::vec3(tc.GetTransform() * glm::vec4(footLocal, 1.0f));
                PlaySoundCue(cuePath, footWorld, volScale, pitchScale);
                foot.Armed = false;
                foot.MinLocalY = y;
                foot.PeakLocalY = y;
                foot.Cooldown = perFootCd;
                m_GlobalFootstepCooldown = 0.11f;
            }
        }
        foot.PrevLocalY = y;
    };

    processFoot(m_LeftFoot, "audio/cues/SC_Footstep_L.kiteasset");
    processFoot(m_RightFoot, "audio/cues/SC_Footstep_R.kiteasset");
}

void LyraControlScript::OnFixedUpdate(Kite::Timestep ts) {
    const float dt = std::max(0.0f, ts.GetSeconds());
    if (!HasComponent<Kite::CharacterControllerComponent>() || !HasComponent<Kite::TransformComponent>()) {
        return;
    }

    auto& ccc = GetComponent<Kite::CharacterControllerComponent>();
    auto& tc = GetComponent<Kite::TransformComponent>();
    ccc.OrientRotationToMovement = false;

    if (!HasComponent<Kite::PawnControlInputComponent>()) {
        return;
    }
    auto& pawn = GetComponent<Kite::PawnControlInputComponent>();

    if (m_WeaponWarmupTicks > 0) {
        --m_WeaponWarmupTicks;
        if (m_WeaponWarmupTicks == 0) {
            SyncWeaponVisuals();
        }
    }

    const bool gameplayBlocked = Kite::Input::IsGameplayInputBlocked();

    // ALS-style Overlay Menu controls (Hold B or Toggle M + Mouse Wheel cycle).
    // Handled regardless of gameplayBlocked so releasing B or pressing M still closes the menu while hovering UI.
    if (Kite::Input::IsKeyJustPressed(Kite::KeyCode::M)) {
        if (!m_OverlayMenuOpen && !gameplayBlocked) {
            OpenOverlayMenu(false);
        } else if (m_OverlayMenuOpen) {
            CloseOverlayMenu(false);
        }
    }
    if (!m_OverlayMenuOpen && !gameplayBlocked && Kite::Input::IsKeyJustPressed(Kite::KeyCode::B)) {
        OpenOverlayMenu(true);
    } else if (m_OverlayMenuOpen && m_OverlayMenuHoldMode && !Kite::Input::IsKeyPressed(Kite::KeyCode::B)) {
        CloseOverlayMenu(true);
    }
    if (m_OverlayMenuOpen) {
        const float wheelY = Kite::Input::GetMouseScrollY();
        if (std::abs(wheelY) > 0.05f) {
            Kite::Input::SetMouseScrollY(0.0f);
            CyclePendingOverlay(wheelY > 0.0f ? -1 : 1);
        }
    }

    bool menuConsumedLeftClick = false;
    if (m_OverlayMenuOpen && !gameplayBlocked &&
        Kite::Input::IsMouseButtonJustPressed(Kite::MouseCode::ButtonLeft)) {
        CloseOverlayMenu(true);
        menuConsumedLeftClick = true;
    }

    // Mode & feature toggles
    if (!gameplayBlocked && Kite::Input::IsKeyJustPressed(Kite::KeyCode::P)) {
        ToggleShowcase();
    }
    if (!gameplayBlocked && Kite::Input::IsKeyJustPressed(Kite::KeyCode::Tab)) {
        ToggleStrafe();
    }
    if (!gameplayBlocked && (Kite::Input::IsKeyJustPressed(Kite::KeyCode::C) || Kite::Input::IsKeyJustPressed(Kite::KeyCode::LeftControl))) {
        ToggleCrouch();
    }
    if (!gameplayBlocked && Kite::Input::IsKeyJustPressed(Kite::KeyCode::F1) && HasComponent<Kite::FootIKComponent>()) {
        ToggleFootIK();
    }
    if (HasComponent<Kite::FootIKComponent>()) {
        GetComponent<Kite::FootIKComponent>().Enabled = m_FootIKUserEnabled && ccc.IsGrounded;
    }
    if (!gameplayBlocked && Kite::Input::IsKeyJustPressed(Kite::KeyCode::F2) && HasComponent<Kite::LocomotionWarpingComponent>()) {
        auto& lw = GetComponent<Kite::LocomotionWarpingComponent>();
        lw.Enabled = !lw.Enabled;
        KITE_INFO("LyraControlScript: LocomotionWarping = {}", lw.Enabled ? "ON" : "OFF");
    }
    if (!gameplayBlocked && Kite::Input::IsKeyJustPressed(Kite::KeyCode::F3) && HasComponent<Kite::LookAtIKComponent>()) {
        ToggleLookAtIK();
    }
    if (!gameplayBlocked && Kite::Input::IsKeyJustPressed(Kite::KeyCode::F4)) {
        ToggleAimOffset();
    }

    m_FireCooldown = std::max(0.0f, m_FireCooldown - dt);
    m_DryFireCooldown = std::max(0.0f, m_DryFireCooldown - dt);

    if (m_IsReloading) {
        if (m_ReloadStance != m_WeaponStance) {
            ResetWeaponReload();
        } else {
            m_ReloadTimer -= dt;
            if (m_ReloadTimer <= 0.0f) {
                const bool isRifle = (m_WeaponStance == WeaponStance::Rifle);
                WeaponAmmoState& ammo = isRifle ? m_RifleAmmo : m_PistolAmmo;
                const int needed = std::max(0, ammo.MagSize - ammo.Mag);
                const int transfer = std::min(needed, ammo.Reserve);
                ammo.Mag += transfer;
                ammo.Reserve -= transfer;
                ResetWeaponReload();
                const glm::vec3 muzzlePos = GetActiveMuzzleWorldPos(m_LastAimOrigin, m_LastCamRayDir);
                PlaySoundCue(isRifle ? "audio/cues/SC_Rifle_ReloadIn.kiteasset"
                                     : "audio/cues/SC_Pistol_ReloadIn.kiteasset",
                             muzzlePos, 1.0f, 1.0f);
            }
        }
    }

    EnsureWeaponAssetsLoaded();
    bool fireTriggeredThisTick = false;
    if (!gameplayBlocked) {
        if (Kite::Input::IsKeyJustPressed(Kite::KeyCode::D1)) {
            SetWeaponStance(WeaponStance::Unarmed, true);
            m_PendingOverlay = m_WeaponStance;
        }
        if (Kite::Input::IsKeyJustPressed(Kite::KeyCode::D2)) {
            SetWeaponStance(WeaponStance::Pistol, true);
            m_PendingOverlay = m_WeaponStance;
        }
        if (Kite::Input::IsKeyJustPressed(Kite::KeyCode::D3)) {
            SetWeaponStance(WeaponStance::Rifle, true);
            m_PendingOverlay = m_WeaponStance;
        }
        if (m_WeaponStance != WeaponStance::Unarmed && Kite::Input::IsKeyJustPressed(Kite::KeyCode::G)) {
            ToggleADS();
        }
        const bool lmbAllowed = !menuConsumedLeftClick &&
            (Kite::Input::GetCursorMode() == Kite::CursorMode::Locked);
        const bool isRifle = (m_WeaponStance == WeaponStance::Rifle);
        const bool fireInput = isRifle
            ? (Kite::Input::IsKeyPressed(Kite::KeyCode::F) ||
               (lmbAllowed && Kite::Input::IsMouseButtonPressed(Kite::MouseCode::ButtonLeft)))
            : (Kite::Input::IsKeyJustPressed(Kite::KeyCode::F) ||
               (lmbAllowed && Kite::Input::IsMouseButtonJustPressed(Kite::MouseCode::ButtonLeft)));
        fireTriggeredThisTick = fireInput && (m_WeaponStance != WeaponStance::Unarmed) &&
            !m_OverlayMenuOpen && (m_FireCooldown <= 0.0f);
        if (Kite::Input::IsKeyJustPressed(Kite::KeyCode::R)) {
            TriggerReload(false);
        }
        if (Kite::Input::IsKeyJustPressed(Kite::KeyCode::V)) {
            TriggerMelee(false);
        }
        if (Kite::Input::IsKeyJustPressed(Kite::KeyCode::X)) {
            TriggerGrenade(false);
        }
        if (Kite::Input::IsKeyJustPressed(Kite::KeyCode::H)) {
            TriggerHitReact();
        }
    }

    // Playback speed controls
    if (!gameplayBlocked && Kite::Input::IsKeyJustPressed(Kite::KeyCode::O)) {
        m_AnimPaused = !m_AnimPaused;
        KITE_INFO("LyraControlScript: Animation {}", m_AnimPaused ? "PAUSED" : "RESUMED");
    }
    if (!gameplayBlocked && Kite::Input::IsKeyJustPressed(Kite::KeyCode::Minus)) {
        m_PlaybackSpeed = std::clamp(m_PlaybackSpeed - 0.15f, 0.1f, 3.0f);
        KITE_INFO("LyraControlScript: PlaybackSpeed = {:.2f}x", m_PlaybackSpeed);
    }
    if (!gameplayBlocked && Kite::Input::IsKeyJustPressed(Kite::KeyCode::Equal)) {
        m_PlaybackSpeed = std::clamp(m_PlaybackSpeed + 0.15f, 0.1f, 3.0f);
        KITE_INFO("LyraControlScript: PlaybackSpeed = {:.2f}x", m_PlaybackSpeed);
    }
    if (!gameplayBlocked && Kite::Input::IsKeyJustPressed(Kite::KeyCode::D0)) {
        m_PlaybackSpeed = 1.0f;
        KITE_INFO("LyraControlScript: PlaybackSpeed reset to 1.00x");
    }

    // Camera orbit via locked cursor (Click for Mouse Control), Right Mouse drag, or Q/E
    const bool allowMouseLook = !gameplayBlocked &&
        ((Kite::Input::GetCursorMode() == Kite::CursorMode::Locked) ||
         Kite::Input::IsMouseButtonPressed(Kite::MouseCode::ButtonRight));
    if (allowMouseLook) {
        const auto delta = Kite::Input::GetMouseDelta();
        const float signX = InvertMouseX ? -1.0f : 1.0f;
        const float signY = InvertMouseY ? -1.0f : 1.0f;
        pawn.ControlEulerDeg.y -= delta.first * MouseSensitivity * signX;
        pawn.ControlEulerDeg.x = std::clamp(pawn.ControlEulerDeg.x - delta.second * MouseSensitivity * signY, -55.0f, 40.0f);
    }
    if (!gameplayBlocked && Kite::Input::IsKeyPressed(Kite::KeyCode::Q)) {
        pawn.ControlEulerDeg.y += 90.0f * dt;
    }
    if (!gameplayBlocked && Kite::Input::IsKeyPressed(Kite::KeyCode::E)) {
        pawn.ControlEulerDeg.y -= 90.0f * dt;
    }

    // Manual movement input
    float forwardInput = 0.0f;
    float rightInput = 0.0f;
    if (!gameplayBlocked) {
        if (Kite::Input::IsKeyPressed(Kite::KeyCode::W) || Kite::Input::IsKeyPressed(Kite::KeyCode::Up)) forwardInput += 1.0f;
        if (Kite::Input::IsKeyPressed(Kite::KeyCode::S) || Kite::Input::IsKeyPressed(Kite::KeyCode::Down)) forwardInput -= 1.0f;
        if (Kite::Input::IsKeyPressed(Kite::KeyCode::D) || Kite::Input::IsKeyPressed(Kite::KeyCode::Right)) rightInput += 1.0f;
        if (Kite::Input::IsKeyPressed(Kite::KeyCode::A) || Kite::Input::IsKeyPressed(Kite::KeyCode::Left)) rightInput -= 1.0f;
    }

    const bool sprintInput = !gameplayBlocked && (Kite::Input::IsKeyPressed(Kite::KeyCode::LeftShift) || Kite::Input::IsKeyPressed(Kite::KeyCode::RightShift));
    const bool jumpPressed = !gameplayBlocked && Kite::Input::IsKeyJustPressed(Kite::KeyCode::Space);
    const bool hasManualInput = (std::abs(forwardInput) > 0.01f) || (std::abs(rightInput) > 0.01f) || jumpPressed;

    if (hasManualInput && AutoShowcase) {
        AutoShowcase = false;
    }

    // Camera view basis (Kite cameras look down -Z)
    const float yawRad = glm::radians(pawn.ControlEulerDeg.y);
    const glm::vec3 camViewForward(-std::sin(yawRad), 0.0f, -std::cos(yawRad));
    const glm::vec3 camRight(std::cos(yawRad), 0.0f, -std::sin(yawRad));

    bool activeCrouch = m_IsCrouching;
    bool activeSprint = sprintInput;
    glm::vec2 moveAxis(0.0f);

    if (!AutoShowcase) {
        moveAxis = glm::vec2(rightInput, -forwardInput);
        if (glm::length(moveAxis) > 1.0f) {
            moveAxis = glm::normalize(moveAxis);
        }
        if (jumpPressed) {
            pawn.JumpRequested = true;
            activeCrouch = false;
            m_IsCrouching = false;
        }
    } else {
        // 16-second showcase: Idle -> Walk F/B/L/R -> Jog F/B/L/R -> Crouch Walk F/R
        m_ShowcaseTime = std::fmod(m_ShowcaseTime + dt, 16.0f);
        activeCrouch = false;
        activeSprint = false;
        if (m_ShowcaseTime < 1.2f) {
            moveAxis = glm::vec2(0.0f, 0.0f);
        } else if (m_ShowcaseTime < 2.8f) {
            moveAxis = glm::vec2(0.0f, -1.0f); // Walk Fwd
        } else if (m_ShowcaseTime < 4.4f) {
            moveAxis = glm::vec2(0.0f, 1.0f);  // Walk Bwd
        } else if (m_ShowcaseTime < 6.0f) {
            moveAxis = glm::vec2(-1.0f, 0.0f); // Walk Left
        } else if (m_ShowcaseTime < 7.6f) {
            moveAxis = glm::vec2(1.0f, 0.0f);  // Walk Right
        } else if (m_ShowcaseTime < 9.2f) {
            activeSprint = true;
            moveAxis = glm::vec2(0.0f, -1.0f); // Jog Fwd
        } else if (m_ShowcaseTime < 10.8f) {
            activeSprint = true;
            moveAxis = glm::vec2(0.707f, -0.707f); // Jog Fwd-Right diagonal (BlendSpace2D!)
        } else if (m_ShowcaseTime < 12.4f) {
            activeSprint = true;
            moveAxis = glm::vec2(-0.707f, 0.707f); // Jog Bwd-Left diagonal
        } else if (m_ShowcaseTime < 14.2f) {
            activeCrouch = true;
            moveAxis = glm::vec2(0.0f, -1.0f); // Crouch Walk Fwd
        } else {
            activeCrouch = true;
            moveAxis = glm::vec2(1.0f, 0.0f);  // Crouch Walk Right
        }
    }

    pawn.MoveAxis = moveAxis;
    pawn.SprintHeld = activeSprint && !activeCrouch;

    ccc.WalkSpeed = activeCrouch ? CrouchSpeed : WalkSpeed;
    ccc.RunSpeed = activeCrouch ? CrouchSpeed : JogSpeed;

    // Compute world-space wish direction once (shared by facing and BlendSpace2D)
    const glm::vec3 wishWorld = camRight * moveAxis.x + (-camViewForward) * moveAxis.y;
    const float wishLen = glm::length(wishWorld);
    const glm::vec3 horizVel(ccc.Velocity.x, 0.0f, ccc.Velocity.z);
    const float horizSpeed = glm::length(horizVel);
    const bool rawMoveInput = (wishLen > 0.05f);

    // Condition rapid WASD tapping for animation without delaying raw physics input (pawn.MoveAxis):
    // - Short 0.10s stop grace prevents Start <-> Stop oscillation across micro-gaps between key taps.
    // - Tighter Pivot speed, sustain, and reversal thresholds prevent rapid WASD spam from lunging
    //   into full reversal pivots while keeping deliberate reversals crisp.
    if (rawMoveInput) {
        m_LastValidWishDir = wishWorld / wishLen;
        m_StopGraceTimer = 0.10f;
        m_MoveSustainTimer += dt;
    } else {
        m_StopGraceTimer = std::max(0.0f, m_StopGraceTimer - dt);
        if (m_StopGraceTimer <= 0.0f) {
            m_MoveSustainTimer = 0.0f;
        }
    }
    const bool isMoving = rawMoveInput || (m_StopGraceTimer > 0.0f && horizSpeed > 0.35f);

    m_PivotTimer = std::max(0.0f, m_PivotTimer - dt);
    m_PivotCooldown = std::max(0.0f, m_PivotCooldown - dt);
    bool pivotJustTriggered = false;
    const float pivotSpeedThresh = activeCrouch ? 2.1f : 2.6f;
    if (rawMoveInput && ccc.IsGrounded && horizSpeed > pivotSpeedThresh &&
        m_MoveSustainTimer >= 0.35f && m_PivotCooldown <= 0.0f) {
        const glm::vec3 wishDir = wishWorld / wishLen;
        const glm::vec3 velDir = horizVel / horizSpeed;
        if (glm::dot(wishDir, velDir) < -0.7f) {
            m_PivotTimer = 0.16f;
            m_PivotCooldown = 0.65f;
            pivotJustTriggered = true;
            m_PivotBlendLocked = false;
        }
    }

    const glm::vec3 desiredDir = rawMoveInput ? (wishWorld / wishLen) : m_LastValidWishDir;

    // Detect camera yaw activity for idle breaks
    const bool cameraMoved = std::abs(pawn.ControlEulerDeg.y - m_LastCameraYawDeg) > 0.1f;
    m_LastCameraYawDeg = pawn.ControlEulerDeg.y;

    // Facing rotation:
    // - StrafeMode while stationary & grounded uses UE5 Lyra Turn-in-Place clips (which bake +/-90 or +/-180 deg
    //   into the root bone, then hold that angle until exitPhase 0.92). We hold tc.Rotation fixed while a Turn clip
    //   plays so there is zero double-rotation, then snap tc.Rotation + NotifyTransformDiscontinuity() in
    //   CompleteTurnSnapIfNeeded() (invoked in both OnLateUpdate and OnFixedUpdate) on the exact frame the FSM
    //   cuts (crossfadeSeconds = 0) back to Idle or Crouching.
    // - StrafeMode while moving faces camera forward (banking +/-45 deg on diagonals).
    // - Orient-to-Move faces movement direction.
    m_TurnPulseTimer = std::max(0.0f, m_TurnPulseTimer - dt);
    m_TurnInPlaceTimer = std::max(0.0f, m_TurnInPlaceTimer - dt);

    const bool snappedTurnExit = CompleteTurnSnapIfNeeded();
    const std::string activeAnimState = GetActiveLocomotionStateName();

    m_CrosshairBloomTimer = std::max(0.0f, m_CrosshairBloomTimer - dt);
    const bool holdRightMouseADS = !gameplayBlocked && !m_OverlayMenuOpen &&
        (Kite::Input::GetCursorMode() == Kite::CursorMode::Locked) &&
        Kite::Input::IsMouseButtonPressed(Kite::MouseCode::ButtonRight);
    m_EffectiveADS = (m_WeaponStance != WeaponStance::Unarmed) && !m_OverlayMenuOpen && (m_IsADS || holdRightMouseADS);

    // Compute 3D crosshair convergence target from FollowCamera center raycast
    // so the weapon barrel aims at the actual world point under the reticle.
    const float pitchRad = glm::radians(pawn.ControlEulerDeg.x);
    glm::vec3 camRayDir = glm::normalize(glm::vec3(
        -std::sin(yawRad) * std::cos(pitchRad),
        std::sin(pitchRad),
        -std::cos(yawRad) * std::cos(pitchRad)));
    glm::vec3 camPos = tc.Translation + glm::vec3(0.0f, activeCrouch ? 1.15f : 1.55f, 0.0f) - camRayDir * 2.5f;
    if (Kite::Entity camEnt = FindWeaponEntity("FollowCamera");
        camEnt && camEnt.HasComponent<Kite::TransformComponent>()) {
        const glm::mat4 camWorld = camEnt.GetComponent<Kite::TransformComponent>().WorldMatrix;
        const glm::vec3 zCol(camWorld[2]);
        if (glm::length(zCol) > 1e-4f) {
            camPos = glm::vec3(camWorld[3]);
            camRayDir = glm::normalize(-zCol);
        }
    }
    glm::vec3 aimTargetWorld = camPos + camRayDir * 60.0f;
    if (m_WeaponStance != WeaponStance::Unarmed) {
        if (auto* sceneData = GetEntity().GetSceneData()) {
            if (auto* rtScene = sceneData->GetRuntimeScene()) {
                if (auto* physScene = rtScene->GetPhysicsScene()) {
                    const float distToCharPlane = glm::dot(tc.Translation - camPos, camRayDir);
                    const float rayStartOffset = std::max(0.0f, distToCharPlane + 0.45f);
                    const glm::vec3 rayStart = camPos + camRayDir * rayStartOffset;
                    Kite::PhysicsQueryFilter filter{};
                    filter.TriggerMode = Kite::QueryTriggerMode::Ignore;
                    Kite::RayCastHit hit{};
                    if (physScene->CastRay(rayStart, camRayDir, 120.0f, hit, filter)) {
                        aimTargetWorld = (hit.Distance >= 2.0f) ? hit.Position : (rayStart + camRayDir * 2.0f);
                    }
                }
            }
        }
    }
    const glm::quat curBasisRot = glm::angleAxis(glm::radians(-MeshForwardYawOffsetDeg), glm::vec3(0.0f, 1.0f, 0.0f)) * tc.Rotation;
    const glm::vec3 curForwardRaw = curBasisRot * glm::vec3(0.0f, 0.0f, 1.0f);
    const glm::vec3 curForward = (std::hypot(curForwardRaw.x, curForwardRaw.z) > 1e-4f)
        ? glm::normalize(glm::vec3(curForwardRaw.x, 0.0f, curForwardRaw.z))
        : m_DesiredFaceDir;
    const glm::vec3 curRight = curBasisRot * glm::vec3(-1.0f, 0.0f, 0.0f);
    const float shoulderHeight = activeCrouch ? 1.02f : 1.42f;
    const glm::vec3 aimOrigin = tc.Translation + glm::vec3(0.0f, shoulderHeight, 0.0f) + curRight * 0.14f + curForward * 0.28f;
    m_LastCamPos = camPos;
    m_LastCamRayDir = camRayDir;
    m_LastAimOrigin = aimOrigin;

    if (fireTriggeredThisTick) {
        ExecuteWeaponShot(camPos, camRayDir, aimOrigin, pawn);
    } else if (m_RecoilAccumPitch > 0.001f && m_FireCooldown <= 0.0f) {
        const float recover = std::min(m_RecoilAccumPitch, 6.5f * dt);
        pawn.ControlEulerDeg.x = std::clamp(pawn.ControlEulerDeg.x - recover, -55.0f, 40.0f);
        m_RecoilAccumPitch -= recover;
    }

    const glm::vec3 toAimTarget = aimTargetWorld - aimOrigin;
    const glm::vec3 aimDirWorld = (glm::length(toAimTarget) > 1e-4f) ? glm::normalize(toAimTarget) : camRayDir;
    const float aimHorizLen = std::hypot(aimDirWorld.x, aimDirWorld.z);
    const glm::vec3 aimHoriz = (aimHorizLen > 1e-4f)
        ? glm::vec3(aimDirWorld.x / aimHorizLen, 0.0f, aimDirWorld.z / aimHorizLen)
        : camViewForward;

    bool holdRotationForTurn = false;
    glm::vec3 targetFaceDir = m_DesiredFaceDir;

    if (StrafeMode && !m_EffectiveADS && !isMoving && ccc.IsGrounded && !AutoShowcase) {
        holdRotationForTurn = true;
        const bool canStartTurn = activeAnimState == "Idle" || activeAnimState == "CrouchIdle" ||
                                  activeAnimState == "IdleADS" ||
                                  activeAnimState == "IdleBreakFidget" || activeAnimState == "IdleBreakScan";
        if (!m_TurnActive && m_TurnPulseTimer <= 0.0f && canStartTurn) {
            const float dotVal = std::clamp(glm::dot(m_DesiredFaceDir, camViewForward), -1.0f, 1.0f);
            // Right-handed Y-up crossY = a.z * b.x - a.x * b.z: positive means camera is CCW (Left) of character.
            const float crossY = m_DesiredFaceDir.z * camViewForward.x - m_DesiredFaceDir.x * camViewForward.z;
            const float yawDeltaDeg = glm::degrees(std::atan2(crossY, dotVal));
            if (std::abs(yawDeltaDeg) >= 85.0f) {
                float stepDeg = 0.0f;
                if (std::abs(yawDeltaDeg) >= 135.0f) {
                    m_TurnInPlaceDir = (yawDeltaDeg > 0.0f) ? -2 : 2;
                    stepDeg = (yawDeltaDeg > 0.0f) ? 180.0f : -180.0f;
                    m_TurnInPlaceTimer = activeCrouch ? 2.40f : 2.40f;
                } else {
                    m_TurnInPlaceDir = (yawDeltaDeg > 0.0f) ? -1 : 1;
                    stepDeg = (yawDeltaDeg > 0.0f) ? 90.0f : -90.0f;
                    m_TurnInPlaceTimer = activeCrouch ? 2.45f : 1.80f;
                }
                m_TurnPulseTimer = 0.14f;
                m_TurnStartYaw = std::atan2(m_DesiredFaceDir.x, m_DesiredFaceDir.z) + glm::radians(MeshForwardYawOffsetDeg);
                m_TurnTargetYaw = m_TurnStartYaw + glm::radians(stepDeg);
                m_TurnActive = true;
                m_TurnStateEntered = false;
            }
        }
        targetFaceDir = m_DesiredFaceDir;
    } else {
        m_TurnActive = false;
        m_TurnStateEntered = false;
        m_TurnInPlaceDir = 0;
        m_TurnPulseTimer = 0.0f;
        m_TurnInPlaceTimer = 0.0f;
        if (m_EffectiveADS) {
            targetFaceDir = aimHoriz;
        } else if (StrafeMode) {
            targetFaceDir = camViewForward;
            if (isMoving) {
                const float wishFwd = glm::dot(desiredDir, camViewForward);
                const float wishRight = glm::dot(desiredDir, camRight);
                // Continuous C-infinity banking: 0 deg on pure W/A/S/D, +/-45 deg on diagonals (W+A/W+D/S+A/S+D),
                // zero discontinuous jumps when switching between cardinal keys.
                const float sin2Theta = std::clamp(2.0f * wishFwd * wishRight, -1.0f, 1.0f);
                const float bankYaw = 0.78539816f * sin2Theta; // (pi/4) * sin(2*theta)
                const glm::vec3 banked = camViewForward * std::cos(bankYaw) + camRight * std::sin(bankYaw);
                if (glm::length(banked) > 1e-4f) {
                    targetFaceDir = glm::normalize(banked);
                }
            }
        } else if (isMoving) {
            targetFaceDir = desiredDir;
        }
    }

    glm::quat targetRot = tc.Rotation;
    if (glm::length(targetFaceDir) > 1e-4f) {
        m_DesiredFaceDir = glm::normalize(targetFaceDir);
        const float targetYaw = std::atan2(m_DesiredFaceDir.x, m_DesiredFaceDir.z) + glm::radians(MeshForwardYawOffsetDeg);
        targetRot = glm::angleAxis(targetYaw, glm::vec3(0.0f, 1.0f, 0.0f));
        if (!holdRotationForTurn && !snappedTurnExit) {
            const float effectiveTurnSpeed = m_EffectiveADS ? std::max(TurnSpeed, 16.0f) : TurnSpeed;
            const float alpha = 1.0f - std::exp(-effectiveTurnSpeed * dt);
            tc.Rotation = glm::normalize(glm::slerp(tc.Rotation, targetRot, std::clamp(alpha, 0.0f, 1.0f)));
        }
    }

    // Idle breaks (alternate Fidget / Scan after standing still without camera movement)
    m_IdleBreakPulseTimer = std::max(0.0f, m_IdleBreakPulseTimer - dt);
    if (!isMoving && !activeCrouch && ccc.IsGrounded && !m_TurnActive && m_TurnPulseTimer <= 0.0f && !AutoShowcase && !cameraMoved) {
        m_IdleTimer += dt;
        if (m_IdleTimer >= 5.5f) {
            m_ActiveIdleBreak = m_NextIdleBreak;
            m_NextIdleBreak = (m_NextIdleBreak == 1) ? 2 : 1;
            m_IdleBreakPulseTimer = 0.16f;
            m_IdleTimer = -4.0f;
        }
    } else {
        m_IdleTimer = 0.0f;
        m_IdleBreakPulseTimer = 0.0f;
        m_ActiveIdleBreak = 0;
    }

    // Project movement into target character local basis (+Z forward, -X right in right-handed Y-up)
    if (HasComponent<Kite::AnimatorComponent>()) {
        auto& anim = GetComponent<Kite::AnimatorComponent>();
        const float menuTimeScale = (m_OverlayMenuOpen && m_OverlayMenuHoldMode) ? 0.35f : 1.0f;
        anim.Playing = !m_AnimPaused;
        anim.PlaybackSpeed = m_PlaybackSpeed * menuTimeScale;

        // Defer additive JumpRecovery until the base FSM exits Land into Locomotion, and only trigger
        // on real downward landings so hopping UP onto stairs/platforms stays crisp.
        if (!ccc.IsGrounded) {
            m_AirTime += dt;
            if (ccc.Velocity.y < 0.0f) {
                m_PeakDownwardSpeed = std::max(m_PeakDownwardSpeed, -ccc.Velocity.y);
            }
            m_PendingJumpRecovery = false;
        } else {
            if (!m_WasGrounded && m_AirTime > 0.12f) {
                const float landVol = std::clamp(0.55f + std::max(0.0f, m_PeakDownwardSpeed - 1.5f) * 0.08f, 0.55f, 1.15f);
                const float landPitch = activeCrouch ? 0.94f : 1.0f;
                PlaySoundCue("audio/cues/SC_Land_Generic.kiteasset", tc.Translation, landVol, landPitch);
                m_FootstepSuppressTimer = 0.22f;
            }
            if (!m_WasGrounded && m_AirTime > 0.15f && m_PeakDownwardSpeed >= 3.5f) {
                m_PendingJumpRecovery = true;
            }
            m_AirTime = 0.0f;
            m_PeakDownwardSpeed = 0.0f;
        }
        m_WasGrounded = ccc.IsGrounded;
        TriggerPendingJumpRecoveryIfReady();

        const glm::quat targetBasisRot = glm::angleAxis(glm::radians(-MeshForwardYawOffsetDeg), glm::vec3(0.0f, 1.0f, 0.0f)) * targetRot;
        const glm::vec3 charForward = targetBasisRot * glm::vec3(0.0f, 0.0f, 1.0f);
        const glm::vec3 charRight = targetBasisRot * glm::vec3(-1.0f, 0.0f, 0.0f);

        const float targetSpeed = activeCrouch ? CrouchSpeed : (pawn.SprintHeld ? JogSpeed : WalkSpeed);
        const float minBlendRadius = activeCrouch ? CrouchSpeed : WalkSpeed;
        const float maxBlendRadius = activeCrouch ? CrouchSpeed : JogSpeed;

        // Clean cardinal direction selection with hysteresis + speed magnitude smoothing
        // so Lyra's 4 cardinal clips never mix incompatible stride counts at 50/50 triangles
        // or linearly drag across (0,0) Idle during rapid WASD switches.
        glm::vec2 blendParam = m_StopBlendParam;
        if (isMoving) {
            const float localRight = glm::dot(desiredDir, charRight);
            const float localFwd = glm::dot(desiredDir, charForward);
            constexpr float kHysteresis = 0.12f;

            if (!m_WasMoving || pivotJustTriggered) {
                if (std::abs(localFwd) >= std::abs(localRight)) {
                    m_CardinalDir = (localFwd >= 0.0f) ? CardinalDir::Forward : CardinalDir::Backward;
                } else {
                    m_CardinalDir = (localRight >= 0.0f) ? CardinalDir::Right : CardinalDir::Left;
                }
            } else {
                const bool isFwdBwd = (m_CardinalDir == CardinalDir::Forward || m_CardinalDir == CardinalDir::Backward);
                if (isFwdBwd) {
                    if (std::abs(localRight) > std::abs(localFwd) + kHysteresis) {
                        m_CardinalDir = (localRight >= 0.0f) ? CardinalDir::Right : CardinalDir::Left;
                    } else {
                        m_CardinalDir = (localFwd >= 0.0f) ? CardinalDir::Forward : CardinalDir::Backward;
                    }
                } else {
                    if (std::abs(localFwd) > std::abs(localRight) + kHysteresis) {
                        m_CardinalDir = (localFwd >= 0.0f) ? CardinalDir::Forward : CardinalDir::Backward;
                    } else {
                        m_CardinalDir = (localRight >= 0.0f) ? CardinalDir::Right : CardinalDir::Left;
                    }
                }
            }

            if (!m_WasMoving) {
                m_AnimSpeed = targetSpeed;
            } else {
                const float spdAlpha = 1.0f - std::exp(-10.0f * dt);
                m_AnimSpeed = std::clamp(m_AnimSpeed + (targetSpeed - m_AnimSpeed) * spdAlpha,
                                         minBlendRadius, maxBlendRadius);
            }

            switch (m_CardinalDir) {
                case CardinalDir::Forward:  blendParam = glm::vec2(0.0f,  m_AnimSpeed); break;
                case CardinalDir::Backward: blendParam = glm::vec2(0.0f, -m_AnimSpeed); break;
                case CardinalDir::Left:     blendParam = glm::vec2(-m_AnimSpeed, 0.0f); break;
                case CardinalDir::Right:    blendParam = glm::vec2( m_AnimSpeed, 0.0f); break;
            }
        }

        // Lock cardinal direction while inside Pivot / CrouchPivot so mid-pivot key taps
        // do not swap to a completely different pivot clip with a different duration.
        const bool inPivotState = (activeAnimState == "Pivot" || activeAnimState == "CrouchPivot");
        if (pivotJustTriggered || (inPivotState && !m_PivotBlendLocked)) {
            m_LatchedPivotBlend = blendParam;
            m_PivotBlendLocked = true;
        } else if (inPivotState && m_PivotBlendLocked) {
            blendParam = m_LatchedPivotBlend;
        } else {
            m_PivotBlendLocked = false;
        }

        if (isMoving) {
            m_StopBlendParam = blendParam;
        } else {
            blendParam = m_StopBlendParam;
        }

        float moveDistDelta = 0.0f;
        if (m_HasPrevPosition && isMoving) {
            const float dx = tc.Translation.x - m_PrevPosition.x;
            const float dz = tc.Translation.z - m_PrevPosition.z;
            const float d = std::hypot(dx, dz);
            moveDistDelta = (d <= 2.0f) ? d : 0.0f;
        }
        if (!m_WasMoving && isMoving && ccc.IsGrounded) {
            const float vNext = std::min(targetSpeed, horizSpeed + ccc.Settings.GroundAcceleration * dt);
            const float predictedDist = 0.5f * (horizSpeed + vNext) * dt;
            moveDistDelta = std::max(moveDistDelta, predictedDist);
        }
        m_PrevPosition = tc.Translation;
        m_HasPrevPosition = true;
        m_WasMoving = isMoving;

        float stopDist = 0.0f;
        if (!isMoving && ccc.IsGrounded) {
            const float vPost = std::max(0.0f, horizSpeed - ccc.Settings.GroundDeceleration * dt);
            stopDist = Kite::DistanceMatching::ComputeStoppingDistance(vPost, ccc.Settings.GroundDeceleration);
        }

        float pivotDist = 0.0f;
        if (isMoving && ccc.IsGrounded && horizSpeed > 0.1f && rawMoveInput) {
            const float vAgainst = -glm::dot(horizVel, desiredDir);
            if (vAgainst > 0.05f) {
                const float vAfter = std::max(0.0f, vAgainst - ccc.Settings.GroundAcceleration * dt);
                pivotDist = Kite::DistanceMatching::ComputeStoppingDistance(vAfter, ccc.Settings.GroundAcceleration);
            }
        }

        anim.SetFloat("StrafeSpeed", blendParam.x);
        anim.SetFloat("ForwardSpeed", blendParam.y);
        anim.SetFloat("StopStrafeSpeed", m_StopBlendParam.x);
        anim.SetFloat("StopForwardSpeed", m_StopBlendParam.y);
        anim.SetFloat("StopDistance", stopDist);
        anim.SetFloat("PivotDistance", pivotDist);
        anim.SetFloat("MoveDistanceDelta", moveDistDelta);
        anim.SetFloat("Speed", horizSpeed);
        anim.SetBool("IsMoving", isMoving);
        anim.SetBool("IsPivoting", m_PivotTimer > 0.0f);
        anim.SetBool("IsCrouching", activeCrouch);
        anim.SetInt("TurnInPlaceDir", (m_TurnPulseTimer > 0.0f) ? m_TurnInPlaceDir : 0);
        anim.SetInt("IdleBreakIndex", (m_IdleBreakPulseTimer > 0.0f) ? m_ActiveIdleBreak : 0);

        // AimOffset (AO_MM_Unarmed_Idle_Ready):
        // - Yaw: LC (-90) turns head CCW (+Y, char left), RC (+90) turns head CW (-Y, char right).
        //   Since crossY = actualForward.z * camViewForward.x - actualForward.x * camViewForward.z > 0
        //   when camera is CCW (left) of character, aimYawDeg = -atan2(crossY, dotVal).
        // - Pitch: CU (+90) tilts up (+Y), CD (-90) tilts down (-Y). ControlEulerDeg.x > 0 tilts -Z up.
        const glm::quat actualBasisRot = glm::angleAxis(glm::radians(-MeshForwardYawOffsetDeg), glm::vec3(0.0f, 1.0f, 0.0f)) * tc.Rotation;
        const glm::vec3 actualForwardRaw = actualBasisRot * glm::vec3(0.0f, 0.0f, 1.0f);
        const glm::vec3 actualForward = (std::hypot(actualForwardRaw.x, actualForwardRaw.z) > 1e-4f)
            ? glm::normalize(glm::vec3(actualForwardRaw.x, 0.0f, actualForwardRaw.z))
            : m_DesiredFaceDir;
        const glm::vec3 desiredAimHoriz = (m_WeaponStance != WeaponStance::Unarmed) ? aimHoriz : camViewForward;
        const float aoDot = std::clamp(glm::dot(actualForward, desiredAimHoriz), -1.0f, 1.0f);
        const float aoCrossY = actualForward.z * desiredAimHoriz.x - actualForward.x * desiredAimHoriz.z;
        const float aimYawDeg = std::clamp(-glm::degrees(std::atan2(aoCrossY, aoDot)), -175.0f, 175.0f);
        const float aimPitchDeg = (m_WeaponStance != WeaponStance::Unarmed)
            ? std::clamp(glm::degrees(std::asin(std::clamp(aimDirWorld.y, -1.0f, 1.0f))), -85.0f, 85.0f)
            : std::clamp(pawn.ControlEulerDeg.x, -85.0f, 85.0f);
        float aimOffsetAlpha = m_AimOffsetUserEnabled ? 1.0f : 0.0f;
        if (AutoShowcase || IsTurnStateName(activeAnimState) ||
            activeAnimState == "IdleBreakFidget" || activeAnimState == "IdleBreakScan") {
            aimOffsetAlpha = 0.0f;
        } else if (IsInAirStateName(activeAnimState)) {
            aimOffsetAlpha *= 0.5f;
        }
        anim.SetFloat("AimYaw", aimYawDeg);
        anim.SetFloat("AimPitch", aimPitchDeg);
        anim.SetFloat("AimOffsetAlpha", aimOffsetAlpha);
        anim.SetBool("IsADS", m_EffectiveADS && !m_TurnActive);
    }

    UpdateCombatFX(dt);
    UpdateADSCamera(dt, m_EffectiveADS);
    SyncPoseMenuUI();
}

KITE_REGISTER_SCRIPT(LyraControlScript)
