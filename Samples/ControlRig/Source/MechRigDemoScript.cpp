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

#include "MechRigDemoScript.hpp"
#include "VehicleControlHub.hpp"

#include <Kite/AudioComponents.hpp>
#include <Kite/CameraComponents.hpp>
#include <Kite/Components.hpp>
#include <Kite/Input.hpp>
#include <Kite/KeyCodes.hpp>
#include <Kite/LightingComponents.hpp>
#include <Kite/Log.hpp>
#include <Kite/PhysicsScene.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneVFXSystem.hpp>
#include <Kite/UIComponents.hpp>
#include <Kite/VFXComponents.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace {
    constexpr float kPi = 3.14159265359f;
    constexpr float kTwoPi = 6.28318530718f;
    constexpr float kFloorClampXZ = 122.0f;

    // Matches Mech_Skeleton.kiteasset bind positions produced by Samples/ControlRig/Tools/generate_mech_rig.py
    constexpr glm::vec3 kCannonCtrlBindOffset{ -0.0083f, 5.1395f, 4.4614f };
    constexpr glm::vec3 kMainGunBindPos{ 0.0f, 3.2642f, -0.1735f };
    constexpr float kBarrelLengthM = 5.6f;

    constexpr std::array<glm::vec3, 4> kBindAnklePos = {{
        {  2.7178f, 0.4553f,  4.4928f }, // 0: leg_fr_04_l
        { -2.7178f, 0.4553f,  4.4928f }, // 1: leg_fr_04_r
        {  3.2613f, 0.4553f, -3.7199f }, // 2: leg_bk_04_l
        { -3.2613f, 0.4553f, -3.7199f }  // 3: leg_bk_04_r
    }};

    constexpr std::array<const char*, 4> kLegCtrlNames = {{
        "leg_fr_04_l_ctrl",
        "leg_fr_04_r_ctrl",
        "leg_bk_04_l_ctrl",
        "leg_bk_04_r_ctrl"
    }};

    constexpr std::array<const char*, 4> kLegPvNames = {{
        "leg_fr_04_l_pv",
        "leg_fr_04_r_pv",
        "leg_bk_04_l_pv",
        "leg_bk_04_r_pv"
    }};

    float WrapAngleRad(float a) {
        while (a > kPi) a -= kTwoPi;
        while (a < -kPi) a += kTwoPi;
        return a;
    }

    float MoveTowardsAngleRad(float current, float target, float maxDelta) {
        const float delta = WrapAngleRad(target - current);
        if (std::abs(delta) <= maxDelta) {
            return WrapAngleRad(target);
        }
        return WrapAngleRad(current + std::copysign(maxDelta, delta));
    }

    float MoveTowards(float current, float target, float maxDelta) {
        const float delta = target - current;
        if (std::abs(delta) <= maxDelta) {
            return target;
        }
        return current + std::copysign(maxDelta, delta);
    }

    float SmoothStep01(float edge0, float edge1, float x) {
        const float denom = std::max(1e-5f, edge1 - edge0);
        const float t = std::clamp((x - edge0) / denom, 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    }

    float ExtractYawFromQuat(const glm::quat& q) {
        const glm::vec3 fwd = glm::normalize(q * glm::vec3(0.0f, 0.0f, 1.0f));
        if (std::abs(fwd.x) < 1e-5f && std::abs(fwd.z) < 1e-5f) {
            return 0.0f;
        }
        return std::atan2(fwd.x, fwd.z);
    }

    glm::vec2 SafeNormXZ(const glm::vec2& v, const glm::vec2& fallback) {
        const float lenSq = glm::dot(v, v);
        if (!std::isfinite(lenSq) || lenSq < 1e-8f) {
            return fallback;
        }
        return v / std::sqrt(lenSq);
    }

    glm::vec3 DirFromYawPitch(float yawRad, float pitchRad) {
        const float cosP = std::cos(pitchRad);
        return glm::normalize(glm::vec3(
            std::sin(yawRad) * cosP,
            std::sin(pitchRad),
            std::cos(yawRad) * cosP));
    }

    // Rotate local +Y (default VFX cone emission axis) onto target world direction.
    glm::quat QuatFromUpY(const glm::vec3& dir) {
        const float len = glm::length(dir);
        const glm::vec3 d = (std::isfinite(len) && len > 1e-4f) ? (dir / len) : glm::vec3(0.0f, 1.0f, 0.0f);
        const float c = glm::dot(glm::vec3(0.0f, 1.0f, 0.0f), d);
        if (c > 0.9999f) {
            return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        }
        if (c < -0.9999f) {
            return glm::angleAxis(kPi, glm::vec3(1.0f, 0.0f, 0.0f));
        }
        const glm::vec3 axis = glm::cross(glm::vec3(0.0f, 1.0f, 0.0f), d);
        return glm::normalize(glm::quat(1.0f + c, axis.x, axis.y, axis.z));
    }

    float SolveBallisticPitchRad(const glm::vec3& pivotPos,
                                 const glm::vec3& targetPos,
                                 float barrelLen,
                                 float muzzleSpeed,
                                 float gravity) {
        const glm::vec3 delta = targetPos - pivotPos;
        const float rTotal = std::hypot(delta.x, delta.z);
        const float hTotal = delta.y;
        const float directPitch = std::atan2(hTotal, std::max(1e-4f, rTotal));
        const float v = std::max(1.0f, muzzleSpeed);
        if (gravity <= 1e-4f || rTotal <= barrelLen + 0.5f) {
            return directPitch;
        }

        float pitch = directPitch;
        for (int iter = 0; iter < 2; ++iter) {
            const float rEff = rTotal - barrelLen * std::cos(pitch);
            const float hEff = hTotal - barrelLen * std::sin(pitch);
            if (rEff <= 0.25f) {
                return std::atan2(hEff, std::max(1e-4f, rEff));
            }
            const float v2 = v * v;
            const float disc = v2 * v2 - gravity * (gravity * rEff * rEff + 2.0f * hEff * v2);
            if (disc < 0.0f) {
                return std::atan2(hEff, rEff);
            }
            pitch = std::atan((v2 - std::sqrt(disc)) / (gravity * rEff));
        }
        return pitch;
    }

    glm::vec3 TraceBallisticImpact(Kite::PhysicsScene* physScene,
                                   const glm::vec3& muzzlePos,
                                   const glm::vec3& barrelDir,
                                   float muzzleSpeed,
                                   float gravity,
                                   float maxRangeDist,
                                   const Kite::Entity& targetEnt) {
        const bool hasTarget = targetEnt && targetEnt.HasComponent<Kite::TransformComponent>();
        const glm::vec3 targetPos = hasTarget
            ? targetEnt.GetComponent<Kite::TransformComponent>().Translation
            : glm::vec3(0.0f);

        const float dtStep = 0.15f;
        const int maxSteps = 18; // 2.7 s max prediction (coarse-to-fine)
        glm::vec3 pos = muzzlePos;
        glm::vec3 vel = glm::normalize(barrelDir) * std::max(1.0f, muzzleSpeed);
        float traveled = 0.0f;

        Kite::PhysicsQueryFilter filter;
        filter.TriggerMode = Kite::QueryTriggerMode::Ignore;

        auto checkSegmentHit = [&](const glm::vec3& a, const glm::vec3& b, glm::vec3& outHit) -> bool {
            const glm::vec3 seg = b - a;
            const float segLen = glm::length(seg);
            if (segLen <= 1e-4f) return false;
            if (hasTarget) {
                const float t = std::clamp(glm::dot(targetPos - a, seg) / (segLen * segLen), 0.0f, 1.0f);
                const glm::vec3 closest = a + seg * t;
                if (glm::length(closest - targetPos) < 1.35f) {
                    outHit = closest;
                    return true;
                }
            }
            if (physScene) {
                Kite::RayCastHit hit{};
                if (physScene->CastRay(a, seg / segLen, segLen, hit, filter)) {
                    outHit = hit.Position;
                    return true;
                }
            }
            return false;
        };

        for (int step = 0; step < maxSteps; ++step) {
            const glm::vec3 coarseStartPos = pos;
            const glm::vec3 coarseStartVel = vel;
            const float prevVy = vel.y;
            vel.y -= gravity * dtStep;
            const glm::vec3 stepVel(vel.x, 0.5f * (prevVy + vel.y), vel.z);
            const glm::vec3 nextPos = pos + stepVel * dtStep;
            const glm::vec3 seg = nextPos - pos;
            const float segLen = glm::length(seg);
            if (segLen <= 1e-4f) {
                break;
            }

            glm::vec3 coarseHit(0.0f);
            if (checkSegmentHit(pos, nextPos, coarseHit)) {
                // Refine only the single hitting coarse segment with 2 half-steps (0.075s each)
                const float subDt = dtStep * 0.5f;
                glm::vec3 sp = coarseStartPos;
                glm::vec3 sv = coarseStartVel;
                for (int sub = 0; sub < 2; ++sub) {
                    const float svy0 = sv.y;
                    sv.y -= gravity * subDt;
                    const glm::vec3 snp = sp + glm::vec3(sv.x, 0.5f * (svy0 + sv.y), sv.z) * subDt;
                    glm::vec3 fineHit(0.0f);
                    if (checkSegmentHit(sp, snp, fineHit)) {
                        return fineHit;
                    }
                    sp = snp;
                }
                return coarseHit;
            }

            if (traveled + segLen >= maxRangeDist) {
                const float frac = std::clamp((maxRangeDist - traveled) / segLen, 0.0f, 1.0f);
                return pos + seg * frac;
            }
            traveled += segLen;
            pos = nextPos;
        }
        return pos;
    }
} // namespace

void MechRigDemoScript::RegisterFields(Kite::ScriptFieldRegistry& reg) {
    reg.AddField("AutoDemo", &MechRigDemoScript::AutoDemo, "Live showcase animation (toggle: P)");
    reg.AddField("TrackTargetMarker", &MechRigDemoScript::TrackTargetMarker, "Track TargetMarker_Aim instead of player crosshair (toggle: T)");
    reg.AddField("FollowCamera", &MechRigDemoScript::FollowCamera, "Drive MainCamera as War Thunder 3rd-person / gunner camera");
    reg.AddField("BarrelAvoidance", &MechRigDemoScript::BarrelAvoidance, "Auto-duck legs and guard barrel depression over hips");
    reg.AddField("MoveSpeed", &MechRigDemoScript::MoveSpeed, 0.5f, 10.0f, "Hull walk speed (m/s)");
    reg.AddField("SprintSpeed", &MechRigDemoScript::SprintSpeed, 1.0f, 14.0f, "Hull sprint speed while holding Shift (m/s)");
    reg.AddField("TurnSpeedDeg", &MechRigDemoScript::TurnSpeedDeg, 15.0f, 180.0f, "Hull turn rate with A/D (deg/s)");
    reg.AddField("TurretTraverseDegPerSec", &MechRigDemoScript::TurretTraverseDegPerSec, 15.0f, 240.0f, "Heavy turret horizontal slew rate (deg/s)");
    reg.AddField("GunElevationDegPerSec", &MechRigDemoScript::GunElevationDegPerSec, 10.0f, 180.0f, "Main gun elevation slew rate (deg/s)");
    reg.AddField("ReloadTime", &MechRigDemoScript::ReloadTime, 0.2f, 5.0f, "Cannon reload cooldown (s)");
    reg.AddField("MuzzleVelocity", &MechRigDemoScript::MuzzleVelocity, 20.0f, 200.0f, "Ballistic shell speed (m/s)");
    reg.AddField("ShellGravity", &MechRigDemoScript::ShellGravity, 0.0f, 30.0f, "Ballistic gravity drop (m/s^2)");
    reg.AddField("StepTriggerDistance", &MechRigDemoScript::StepTriggerDistance, 0.4f, 2.2f, "Distance from ideal foothold before stepping (m)");
    reg.AddField("StepDuration", &MechRigDemoScript::StepDuration, 0.12f, 0.6f, "Duration of one diagonal step swing (s)");
    reg.AddField("CrouchDepth", &MechRigDemoScript::CrouchDepth, 0.1f, 1.2f, "Body lower offset when crouching (C toggle, m)");
    reg.AddField("MouseSensitivity", &MechRigDemoScript::MouseSensitivity, 0.0005f, 0.015f, "Camera/turret mouse sensitivity (rad/px)");
    reg.AddField("CameraDistance", &MechRigDemoScript::CameraDistance, 8.5f, 26.0f, "Default 3rd-person camera distance (m)");
    reg.AddField("BodySwayAmplitude", &MechRigDemoScript::BodySwayAmplitude, 0.0f, 1.2f, "Auto demo vertical crouch/heave amplitude (m)");
    reg.AddField("StepHeight", &MechRigDemoScript::StepHeight, 0.0f, 1.5f, "Diagonal spider-gait foot lift height (m)");
    reg.AddField("RecoilKickCm", &MechRigDemoScript::RecoilKickCm, 0.0f, 120.0f, "Main gun recoil kick along bore (cm)");
}

void MechRigDemoScript::OnCreate() {
    m_Time = 0.0f;
    m_RecoilOffsetCm = 0.0f;
    m_RecoilImpulse = 0.0f;
    m_RecoilTimer = 0.0f;
    m_ReloadCooldown = 0.0f;
    m_VelXZ = glm::vec2(0.0f);
    m_GunnerZoom = false;
    m_ZoomBlend = 0.0f;
    m_CamShake = 0.0f;
    m_Crouching = false;
    m_CrouchBlend = 0.0f;
    m_WalkBobPhase = 0.0f;
    m_LandingBump = 0.0f;
    m_TerrainPitch = 0.0f;
    m_TerrainRoll = 0.0f;
    m_GroundYInitialized = false;
    m_CamInitialized = false;
    m_CamDist = std::clamp(CameraDistance, 8.5f, 26.0f);

    if (HasComponent<Kite::TransformComponent>()) {
        const auto& tc = GetComponent<Kite::TransformComponent>();
        m_SpawnPos = tc.Translation;
        m_SpawnRot = glm::normalize(tc.Rotation);
        m_ChassisYawRad = ExtractYawFromQuat(m_SpawnRot);
    } else {
        m_SpawnPos = glm::vec3(0.0f, 0.300651f, 0.0f);
        m_SpawnRot = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        m_ChassisYawRad = 0.0f;
    }

    m_TurretYawWorldRad = m_ChassisYawRad;
    m_GunPitchRad = 0.14f;
    m_CamYawRad = m_ChassisYawRad;
    m_CamPitchRad = -0.18f;
    m_RenderCamYawRad = m_CamYawRad;
    m_RenderCamPitchRad = m_CamPitchRad;
    m_RenderCamDist = m_CamDist;
    m_RenderZoomBlend = 0.0f;
    m_CurrentBarrelDirWorld = DirFromYawPitch(m_TurretYawWorldRad, m_GunPitchRad);
    m_SmoothedAimDirWorld = m_CurrentBarrelDirWorld;
    m_SmoothedMaxAvoid = 0.0f;
    m_CurrentGunDirXZ = glm::vec3(std::sin(m_TurretYawWorldRad), 0.0f, std::cos(m_TurretYawWorldRad));
    m_RecoilDirXZ = glm::vec2(m_CurrentGunDirXZ.x, m_CurrentGunDirXZ.z);
    m_DesiredAimWorldPos = m_SpawnPos + m_CurrentBarrelDirWorld * 35.0f + glm::vec3(0.0f, 3.6f, 0.0f);
    m_ActualAimWorldPos = m_DesiredAimWorldPos;
    m_CurrentMuzzleWorld = m_SpawnPos + kMainGunBindPos + m_CurrentBarrelDirWorld * kBarrelLengthM;

    m_FxPoolReady = false;
    m_TargetMarkerEnt = Kite::Entity{};
    m_LastTraceZeroRange = -1.0f;
    m_TraceRefreshAccum = 1.0f;
    m_MuzzleFlashEnt = Kite::Entity{};
    m_TurretServoAudioEnt = Kite::Entity{};
    m_TurretServoGain = 0.0f;
    m_WasReloading = false;
    m_MuzzleFlashTimer = 0.0f;
    for (auto& s : m_Shells) s = ActiveShell{};
    for (auto& e : m_Explosions) e = ActiveExplosion{};

    ResetGaitState();

    m_PrevAutoDemo = AutoDemo;
    m_PrevP = false;
    m_PrevR = false;
    m_PrevT = false;
    m_PrevC = false;
    m_PrevV = false;
    m_PrevSpace = false;
    m_PrevLMB = false;
    m_PrevRMB = false;

    EnsureFxPool();
    PlaySoundCue("audio/cues/SC_Mech_PowerUp.kiteasset", m_SpawnPos + glm::vec3(0.0f, 3.0f, 0.0f), 0.75f, 1.0f);
    SetUI("hudVisible", !AutoDemo && FollowCamera);
    SetUI("gunReticleVisible", false);
    SetUI("gunnerZoom", false);

    KITE_INFO("MechRigDemo [War Thunder Mode]: Click viewport to lock mouse | Mouse/Arrows: Turret Aim | LMB/Space: Fire | RMB/V: Gunner Zoom | W/S: Drive | A/D: Turn Hull | Q/E: Strafe | Shift: Sprint | Scroll: Zoom | C: Crouch | T: Target Lock | P: AutoDemo | R: Reset");
}

Kite::Entity MechRigDemoScript::FindEntityByTag(const char* tag) const {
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

Kite::Entity MechRigDemoScript::GetTargetMarkerEntity() {
    if (m_TargetMarkerEnt && m_TargetMarkerEnt.HasComponent<Kite::TransformComponent>()) {
        return m_TargetMarkerEnt;
    }
    m_TargetMarkerEnt = FindEntityByTag("TargetMarker_Aim");
    return m_TargetMarkerEnt;
}

bool MechRigDemoScript::SampleGround(const glm::vec2& worldXZ,
                                     float refY,
                                     glm::vec3& outHitPos,
                                     glm::vec3& outHitNorm) const {
    auto* sceneData = GetEntity().GetSceneData();
    Kite::PhysicsScene* physScene = (sceneData && sceneData->GetRuntimeScene())
        ? sceneData->GetRuntimeScene()->GetPhysicsScene()
        : nullptr;
    if (physScene) {
        Kite::PhysicsQueryFilter filter;
        filter.TriggerMode = Kite::QueryTriggerMode::Ignore;
        Kite::RayCastHit hit{};
        const glm::vec3 origin(worldXZ.x, refY + 3.5f, worldXZ.y);
        if (physScene->CastRay(origin, glm::vec3(0.0f, -1.0f, 0.0f), 9.0f, hit, filter)) {
            outHitPos = hit.Position;
            const float nLen = glm::length(hit.Normal);
            outHitNorm = (std::isfinite(nLen) && nLen > 1e-4f)
                ? (hit.Normal / nLen)
                : glm::vec3(0.0f, 1.0f, 0.0f);
            return true;
        }
    }

    outHitPos = glm::vec3(worldXZ.x, 0.0f, worldXZ.y);
    outHitNorm = glm::vec3(0.0f, 1.0f, 0.0f);
    return false;
}

void MechRigDemoScript::SetEntityVisible(Kite::Entity ent, bool visible) const {
    if (!ent || !ent.HasComponent<Kite::EntityStateComponent>()) {
        return;
    }
    auto& es = ent.GetComponent<Kite::EntityStateComponent>();
    es.VisibleSelf = visible;
    es.VisibleInHierarchy = visible;
}

void MechRigDemoScript::EnsureFxPool() {
    if (m_FxPoolReady) {
        return;
    }
    auto* sceneData = GetEntity().GetSceneData();
    if (!sceneData || !sceneData->CanMutate()) {
        return;
    }

    // Borrow preloaded 120mm CannonShell GPU mesh & PBR material from hidden CannonShellTemplate.
    std::shared_ptr<Kite::RHI::RHIMesh> shellRhiMesh;
    std::shared_ptr<const Kite::KiteMeshSource> shellSource;
    std::string shellAssetPath = "models/CannonShell.kiteasset";
    bool hasTemplateMat = false;
    Kite::MaterialComponent templateMat{};
    Kite::Entity shellTemplate = FindEntityByTag("CannonShellTemplate");
    if (!shellTemplate) {
        shellTemplate = FindEntityByTag("TargetMarker_Aim");
    }
    if (shellTemplate && shellTemplate.HasComponent<Kite::MeshInstance3D>()) {
        const auto& srcMesh = shellTemplate.GetComponent<Kite::MeshInstance3D>();
        shellRhiMesh = srcMesh.RHIMeshAsset;
        shellSource = srcMesh.Source;
        if (!srcMesh.AssetPath.empty()) {
            shellAssetPath = srcMesh.AssetPath;
        }
    }
    if (shellTemplate && shellTemplate.HasComponent<Kite::MaterialComponent>()) {
        templateMat = shellTemplate.GetComponent<Kite::MaterialComponent>();
        hasTemplateMat = true;
    }

    // Light-only unshadowed muzzle flash entity (visual blast rendered by VFX_CannonMuzzleBlast).
    m_MuzzleFlashEnt = sceneData->CreateEntity("WT_MuzzleFlashLight");
    if (m_MuzzleFlashEnt) {
        auto& pl = m_MuzzleFlashEnt.AddComponent<Kite::PointLightComponent>(glm::vec3(1.0f, 0.72f, 0.28f), 14.0f, 12.0f, 1.5f);
        pl.Shadows.CastShadows = false;
        SetEntityVisible(m_MuzzleFlashEnt, false);
    }

    // Glowing plasma laser beam visual for WeaponMode::LaserCutter ([2] LASER CUT).
    m_LaserBeamEnt = sceneData->CreateEntity("WT_LaserBeam");
    if (m_LaserBeamEnt) {
        auto& bm = m_LaserBeamEnt.AddComponent<Kite::MeshInstance3D>(
            "builtin://cube", 3, 1.0f,
            glm::vec4(1.0f, 0.45f, 0.08f, 1.0f),
            glm::vec4(1.0f, 0.85f, 0.35f, 1.0f));
        bm.CastRTShadows = false;
        bm.ReceiveDecals = false;
        auto& bmat = m_LaserBeamEnt.AddComponent<Kite::MaterialComponent>();
        bmat.AlbedoColor = glm::vec4(1.0f, 0.55f, 0.12f, 1.0f);
        bmat.EmissionColor = glm::vec3(1.0f, 0.42f, 0.06f);
        bmat.EmissionIntensity = 18.0f;
        bmat.Roughness = 0.2f;
        bmat.Metallic = 0.0f;
        SetEntityVisible(m_LaserBeamEnt, false);
    }

    for (size_t i = 0; i < m_Shells.size(); ++i) {
        auto ent = sceneData->CreateEntity("WT_Shell_" + std::to_string(i));
        if (ent) {
            auto& mesh = ent.AddComponent<Kite::MeshInstance3D>(
                shellAssetPath, 3, 1.0f,
                glm::vec4(1.0f, 0.78f, 0.22f, 1.0f),
                glm::vec4(1.0f, 0.78f, 0.22f, 1.0f));
            mesh.RHIMeshAsset = shellRhiMesh;
            mesh.Source = shellSource;
            mesh.CastRTShadows = false;
            mesh.ReceiveDecals = false;
            if (hasTemplateMat) {
                ent.AddComponent<Kite::MaterialComponent>(templateMat);
            }
            if (ent.HasComponent<Kite::TransformComponent>()) {
                ent.GetComponent<Kite::TransformComponent>().Scale = glm::vec3(1.0f);
            }
            auto& pl = ent.AddComponent<Kite::PointLightComponent>(glm::vec3(1.0f, 0.65f, 0.18f), 5.0f, 6.0f, 1.5f);
            pl.Shadows.CastShadows = false;
            auto& vfx = ent.AddComponent<Kite::VFXComponent>();
            vfx.SetReference(Kite::UUID(7300000000006000003ULL), "vfx/VFX_ShellTrail.kiteasset");
            vfx.Active = false;
            vfx.AutoPlay = true;
            vfx.Visible = false;
            SetEntityVisible(ent, false);
        }
        m_Shells[i].Ent = ent;
        m_Shells[i].Active = false;
    }

    // Light-only unshadowed explosion entities (visual fireball/smoke/sparks rendered by VFX_CannonExplosion).
    for (size_t i = 0; i < m_Explosions.size(); ++i) {
        auto ent = sceneData->CreateEntity("WT_ExplosionLight_" + std::to_string(i));
        if (ent) {
            auto& pl = ent.AddComponent<Kite::PointLightComponent>(glm::vec3(1.0f, 0.50f, 0.12f), 38.0f, 22.0f, 1.4f);
            pl.Shadows.CastShadows = false;
            SetEntityVisible(ent, false);
        }
        m_Explosions[i].Ent = ent;
        m_Explosions[i].Active = false;
    }

    // Looping spatialized hydraulic turret traverse servo audio.
    m_TurretServoAudioEnt = sceneData->CreateEntity("WT_TurretServoAudio");
    if (m_TurretServoAudioEnt) {
        auto& asc = m_TurretServoAudioEnt.AddComponent<Kite::AudioSourceComponent>(
            "audio/turret_rotate.mp3", false, true, 0.0f);
        asc.Loop = true;
        asc.PlayOnAwake = false;
        asc.Spatialized = true;
        asc.MinDistance = 6.0f;
        asc.MaxDistance = 55.0f;
        asc.Bus = "SFX";
        asc.InitSource();
    }

    m_FxPoolReady = true;
}

void MechRigDemoScript::ResetFxState() {
    m_MuzzleFlashTimer = 0.0f;
    m_TurretServoGain = 0.0f;
    if (m_TurretServoAudioEnt && m_TurretServoAudioEnt.HasComponent<Kite::AudioSourceComponent>()) {
        auto& asc = m_TurretServoAudioEnt.GetComponent<Kite::AudioSourceComponent>();
        if (asc.IsPlaying()) {
            asc.Stop();
        }
    }
    auto* sceneData = GetEntity().GetSceneData();
    auto* rtScene = sceneData ? sceneData->GetRuntimeScene() : nullptr;
    SetEntityVisible(m_MuzzleFlashEnt, false);
    SetEntityVisible(m_LaserBeamEnt, false);
    for (auto& s : m_Shells) {
        s.Active = false;
        s.Life = 0.0f;
        if (s.Ent && s.Ent.HasComponent<Kite::VFXComponent>()) {
            auto& vfx = s.Ent.GetComponent<Kite::VFXComponent>();
            if (rtScene && vfx.RuntimeHandle.IsValid()) {
                rtScene->GetVFXSystem().StopAndClear(vfx.RuntimeHandle);
            }
            vfx.Active = false;
            vfx.Visible = false;
        }
        SetEntityVisible(s.Ent, false);
    }
    for (auto& e : m_Explosions) {
        e.Active = false;
        e.Timer = 0.0f;
        SetEntityVisible(e.Ent, false);
    }
}

void MechRigDemoScript::ResetGaitState() {
    for (auto& leg : m_Legs) {
        leg = LegGaitState{};
    }
    m_LastSteppedPair = 1;
}

void MechRigDemoScript::TriggerRecoil(const glm::vec3& gunDirXZ) {
    m_RecoilOffsetCm = std::max(0.0f, RecoilKickCm);
    m_RecoilImpulse = 1.0f;
    m_CamShake = 1.0f;
    m_RecoilDirXZ = SafeNormXZ(glm::vec2(gunDirXZ.x, gunDirXZ.z), glm::vec2(0.0f, 1.0f));
}

void MechRigDemoScript::FireCannon(const glm::vec3& muzzleWorld, const glm::vec3& barrelDirWorld) {
    TriggerRecoil(glm::vec3(barrelDirWorld.x, 0.0f, barrelDirWorld.z));
    m_ReloadCooldown = std::max(0.2f, ReloadTime);
    m_WasReloading = true;
    m_MuzzleFlashTimer = 0.14f;
    PlaySoundCue("audio/cues/SC_Cannon_Fire.kiteasset", muzzleWorld, 1.0f, 1.0f);

    if (m_MuzzleFlashEnt && m_MuzzleFlashEnt.HasComponent<Kite::TransformComponent>()) {
        auto& mfTc = m_MuzzleFlashEnt.GetComponent<Kite::TransformComponent>();
        mfTc.Translation = muzzleWorld + barrelDirWorld * 0.45f;
        SetEntityVisible(m_MuzzleFlashEnt, true);
        if (m_MuzzleFlashEnt.HasComponent<Kite::PointLightComponent>()) {
            m_MuzzleFlashEnt.GetComponent<Kite::PointLightComponent>().Intensity = 14.0f;
        }
    }

    if (auto* sceneData = GetEntity().GetSceneData()) {
        if (auto* rtScene = sceneData->GetRuntimeScene()) {
            rtScene->GetVFXSystem().SpawnTransientEffectByAsset(
                Kite::UUID(7300000000006000001ULL),
                "vfx/VFX_CannonMuzzleBlast.kiteasset",
                muzzleWorld,
                QuatFromUpY(barrelDirWorld),
                glm::vec3(1.0f),
                10,
                ++m_VfxSeedCounter,
                rtScene->GetPhysicsScene());
        }
    }

    for (auto& s : m_Shells) {
        if (!s.Active) {
            s.Active = true;
            s.Pos = muzzleWorld;
            s.Vel = glm::normalize(barrelDirWorld) * MuzzleVelocity;
            s.Life = 5.5f;
            if (s.Ent && s.Ent.HasComponent<Kite::TransformComponent>()) {
                auto& sTc = s.Ent.GetComponent<Kite::TransformComponent>();
                sTc.Translation = s.Pos;
                sTc.Rotation = glm::quatLookAt(-glm::normalize(s.Vel), glm::vec3(0.0f, 1.0f, 0.0f));
                sTc.Scale = glm::vec3(1.0f);
            }
            if (s.Ent && s.Ent.HasComponent<Kite::VFXComponent>()) {
                auto& vfx = s.Ent.GetComponent<Kite::VFXComponent>();
                vfx.Active = true;
                vfx.Visible = true;
                if (auto* sd = GetEntity().GetSceneData()) {
                    if (auto* rt = sd->GetRuntimeScene()) {
                        auto& vfxSys = rt->GetVFXSystem();
                        const auto h = vfxSys.EnsureInstance(
                            *sd, static_cast<entt::entity>(s.Ent), rt->GetPhysicsScene());
                        if (h.IsValid()) {
                            vfxSys.Restart(h, rt->GetPhysicsScene());
                            vfxSys.NotifyTeleportCut(h);
                        }
                    }
                }
            }
            SetEntityVisible(s.Ent, true);
            break;
        }
    }
}

void MechRigDemoScript::SpawnExplosion(const glm::vec3& pos, const glm::vec3& hitNormal, float scaleMul) {
    const float nLen = glm::length(hitNormal);
    const glm::vec3 n = (std::isfinite(nLen) && nLen > 1e-4f) ? (hitNormal / nLen) : glm::vec3(0.0f, 1.0f, 0.0f);
    PlaySoundCue("audio/cues/SC_Cannon_Explosion.kiteasset", pos, std::clamp(scaleMul, 0.8f, 1.25f), 1.0f);
    // M70-E0: Apply radial blast damage to any nearby DestructibleComponent walls/pillars.
    (void)ApplyDestructibleRadialDamage(pos, 1.75f * scaleMul, 110.0f * scaleMul, 14.0f * scaleMul, 1.6f);

    if (auto* sceneData = GetEntity().GetSceneData()) {
        if (auto* rtScene = sceneData->GetRuntimeScene()) {
            auto& vfxSys = rtScene->GetVFXSystem();
            auto* phys = rtScene->GetPhysicsScene();
            vfxSys.SpawnTransientEffectByAsset(
                Kite::UUID(7300000000006000002ULL),
                "vfx/VFX_CannonExplosion.kiteasset",
                pos + n * 0.65f,
                QuatFromUpY(n),
                glm::vec3(scaleMul),
                10,
                ++m_VfxSeedCounter,
                phys);
            vfxSys.SpawnTransientEffectByAsset(
                Kite::UUID(7300000000006000005ULL),
                "vfx/VFX_ImpactBurningFire.kiteasset",
                pos + n * 0.35f,
                glm::quat(1.0f, 0.0f, 0.0f, 0.0f),
                glm::vec3(scaleMul),
                9,
                ++m_VfxSeedCounter,
                phys);
        }
    }

    for (auto& ex : m_Explosions) {
        if (!ex.Active) {
            ex.Active = true;
            ex.Pos = pos;
            ex.Timer = 0.0f;
            ex.Duration = 0.52f * std::max(0.6f, scaleMul);
            if (ex.Ent && ex.Ent.HasComponent<Kite::TransformComponent>()) {
                ex.Ent.GetComponent<Kite::TransformComponent>().Translation = pos + n * 0.55f;
            }
            if (ex.Ent && ex.Ent.HasComponent<Kite::PointLightComponent>()) {
                ex.Ent.GetComponent<Kite::PointLightComponent>().Intensity = 38.0f * scaleMul;
            }
            SetEntityVisible(ex.Ent, true);
            return;
        }
    }
    // Fallback: reuse slot 0 when all slots are busy.
    auto& ex = m_Explosions[0];
    ex.Active = true;
    ex.Pos = pos;
    ex.Timer = 0.0f;
    ex.Duration = 0.52f * std::max(0.6f, scaleMul);
    if (ex.Ent && ex.Ent.HasComponent<Kite::TransformComponent>()) {
        ex.Ent.GetComponent<Kite::TransformComponent>().Translation = pos + n * 0.55f;
    }
    if (ex.Ent && ex.Ent.HasComponent<Kite::PointLightComponent>()) {
        ex.Ent.GetComponent<Kite::PointLightComponent>().Intensity = 38.0f * scaleMul;
    }
    SetEntityVisible(ex.Ent, true);
}

void MechRigDemoScript::UpdateBallisticsAndFx(float dt) {
    if (m_MuzzleFlashTimer > 0.0f) {
        m_MuzzleFlashTimer -= dt;
        const float k = std::clamp(m_MuzzleFlashTimer / 0.14f, 0.0f, 1.0f);
        if (m_MuzzleFlashEnt && m_MuzzleFlashEnt.HasComponent<Kite::PointLightComponent>()) {
            m_MuzzleFlashEnt.GetComponent<Kite::PointLightComponent>().Intensity = 14.0f * k;
        }
        if (m_MuzzleFlashTimer <= 0.0f) {
            SetEntityVisible(m_MuzzleFlashEnt, false);
        }
    }

    auto* sceneData = GetEntity().GetSceneData();
    Kite::PhysicsScene* physScene = (sceneData && sceneData->GetRuntimeScene())
        ? sceneData->GetRuntimeScene()->GetPhysicsScene()
        : nullptr;
    const Kite::Entity targetEnt = GetTargetMarkerEntity();
    const bool hasTarget = targetEnt && targetEnt.HasComponent<Kite::TransformComponent>();
    const glm::vec3 targetPos = hasTarget
        ? targetEnt.GetComponent<Kite::TransformComponent>().Translation
        : glm::vec3(0.0f);

    for (auto& s : m_Shells) {
        if (!s.Active) continue;
        s.Life -= dt;
        if (s.Life <= 0.0f || s.Pos.y < -2.0f) {
            s.Active = false;
            if (s.Ent && s.Ent.HasComponent<Kite::VFXComponent>()) {
                auto& vfx = s.Ent.GetComponent<Kite::VFXComponent>();
                if (sceneData && sceneData->GetRuntimeScene() && vfx.RuntimeHandle.IsValid()) {
                    sceneData->GetRuntimeScene()->GetVFXSystem().StopAndClear(vfx.RuntimeHandle);
                }
                vfx.Active = false;
                vfx.Visible = false;
            }
            SetEntityVisible(s.Ent, false);
            continue;
        }

        const glm::vec3 prevPos = s.Pos;
        const float prevVy = s.Vel.y;
        s.Vel.y -= ShellGravity * dt;
        const glm::vec3 stepVel(s.Vel.x, 0.5f * (prevVy + s.Vel.y), s.Vel.z);
        const glm::vec3 nextPos = prevPos + stepVel * dt;
        const glm::vec3 seg = nextPos - prevPos;
        const float segLen = glm::length(seg);
        bool hitSomething = false;
        glm::vec3 hitPos = nextPos;
        glm::vec3 hitNormal(0.0f, 1.0f, 0.0f);

        if (hasTarget) {
            const float t = (segLen > 1e-4f)
                ? std::clamp(glm::dot(targetPos - prevPos, seg) / (segLen * segLen), 0.0f, 1.0f)
                : 0.0f;
            const glm::vec3 closest = prevPos + seg * t;
            if (glm::length(closest - targetPos) < 1.35f) {
                hitSomething = true;
                hitPos = closest;
                hitNormal = (segLen > 1e-4f) ? (-seg / segLen) : glm::vec3(0.0f, 1.0f, 0.0f);
                KITE_INFO("MechRigDemo: DIRECT HIT on TargetMarker_Aim!");
                SpawnExplosion(hitPos, hitNormal, 1.45f);
            }
        }

        if (!hitSomething && physScene && segLen > 1e-4f) {
            Kite::PhysicsQueryFilter filter;
            filter.TriggerMode = Kite::QueryTriggerMode::Ignore;
            Kite::RayCastHit hit{};
            if (physScene->CastRay(prevPos, seg / segLen, segLen, hit, filter)) {
                hitSomething = true;
                hitPos = hit.Position;
                hitNormal = hit.Normal;
                SpawnExplosion(hitPos, hitNormal, 1.0f);
            }
        }

        if (hitSomething) {
            s.Active = false;
            if (s.Ent && s.Ent.HasComponent<Kite::VFXComponent>()) {
                auto& vfx = s.Ent.GetComponent<Kite::VFXComponent>();
                if (sceneData && sceneData->GetRuntimeScene() && vfx.RuntimeHandle.IsValid()) {
                    sceneData->GetRuntimeScene()->GetVFXSystem().StopAndClear(vfx.RuntimeHandle);
                }
                vfx.Active = false;
                vfx.Visible = false;
            }
            SetEntityVisible(s.Ent, false);
        } else {
            s.Pos = nextPos;
            if (s.Ent && s.Ent.HasComponent<Kite::TransformComponent>()) {
                auto& sTc = s.Ent.GetComponent<Kite::TransformComponent>();
                sTc.Translation = s.Pos;
                const glm::vec3 velDir = glm::normalize(s.Vel);
                sTc.Rotation = glm::quatLookAt(-velDir, glm::vec3(0.0f, 1.0f, 0.0f));
            }
        }
    }

    for (auto& ex : m_Explosions) {
        if (!ex.Active) continue;
        ex.Timer += dt;
        const float t = std::clamp(ex.Timer / std::max(0.05f, ex.Duration), 0.0f, 1.0f);
        if (ex.Ent && ex.Ent.HasComponent<Kite::PointLightComponent>()) {
            ex.Ent.GetComponent<Kite::PointLightComponent>().Intensity = 38.0f * (1.0f - t) * (1.0f - t);
        }
        if (ex.Timer >= ex.Duration) {
            ex.Active = false;
            SetEntityVisible(ex.Ent, false);
        }
    }
}

void MechRigDemoScript::UpdateCameraAndAim(float dt) {
    const bool blocked = Kite::Input::IsGameplayInputBlocked();
    const bool cursorLocked = (Kite::Input::GetCursorMode() == Kite::CursorMode::Locked);

    if (!blocked) {
        const bool mouseLookActive =
            cursorLocked || Kite::Input::IsMouseButtonPressed(Kite::MouseCode::ButtonRight);
        if (mouseLookActive) {
            const auto delta = Kite::Input::GetMouseDelta();
            const float sens = MouseSensitivity * glm::mix(1.0f, 0.45f, m_ZoomBlend);
            m_CamYawRad = WrapAngleRad(m_CamYawRad - delta.first * sens);
            m_CamPitchRad = std::clamp(m_CamPitchRad - delta.second * sens, -0.66f, 0.42f);
        }

        const float arrowRate = 1.7f * dt;
        if (Kite::Input::IsKeyPressed(Kite::KeyCode::Left))  m_CamYawRad = WrapAngleRad(m_CamYawRad + arrowRate);
        if (Kite::Input::IsKeyPressed(Kite::KeyCode::Right)) m_CamYawRad = WrapAngleRad(m_CamYawRad - arrowRate);
        if (Kite::Input::IsKeyPressed(Kite::KeyCode::Up))    m_CamPitchRad = std::clamp(m_CamPitchRad + arrowRate * 0.7f, -0.66f, 0.42f);
        if (Kite::Input::IsKeyPressed(Kite::KeyCode::Down))  m_CamPitchRad = std::clamp(m_CamPitchRad - arrowRate * 0.7f, -0.66f, 0.42f);

        const float scrollY = Kite::Input::GetMouseScrollY();
        if (std::abs(scrollY) > 1e-4f) {
            m_CamDist = std::clamp(m_CamDist - scrollY * 1.2f, 8.5f, 26.0f);
        }

        const bool vDown = Kite::Input::IsKeyPressed(Kite::KeyCode::V);
        const bool rmbLockedDown = cursorLocked && Kite::Input::IsMouseButtonPressed(Kite::MouseCode::ButtonRight);
        if ((vDown && !m_PrevV) || (rmbLockedDown && !m_PrevRMB)) {
            m_GunnerZoom = !m_GunnerZoom;
        }
        m_PrevV = vDown;
        m_PrevRMB = rmbLockedDown;
    }

    if (!HasComponent<Kite::TransformComponent>()) {
        return;
    }

    m_ZoomBlend = glm::mix(m_ZoomBlend, (!AutoDemo && m_GunnerZoom) ? 1.0f : 0.0f, 1.0f - std::exp(-12.0f * dt));
    m_CamShake *= std::exp(-10.0f * dt);
    if (m_CamShake < 0.001f) m_CamShake = 0.0f;

    const glm::vec3 mechPos = GetComponent<Kite::TransformComponent>().Translation;
    const glm::vec3 camFwd = DirFromYawPitch(m_CamYawRad, m_CamPitchRad);

    // Smooth ONLY the pivot (never the orbit boom) so mouse look is 1:1 with zero chord wobble or parallax lag.
    const glm::vec3 orbitPivot = mechPos + glm::vec3(0.0f, 5.2f, 0.0f);
    const glm::vec3 gunnerPivot = mechPos + glm::vec3(0.0f, 4.45f, 0.0f) + m_CurrentBarrelDirWorld * 2.4f;
    const glm::vec3 rawPivot = glm::mix(orbitPivot, gunnerPivot, m_ZoomBlend);

    if (!m_CamInitialized || dt <= 1e-6f) {
        m_SmoothedPivot = rawPivot;
        m_CamInitialized = true;
    } else {
        const float pivotAlpha = 1.0f - std::exp(-14.0f * dt);
        m_SmoothedPivot = glm::mix(m_SmoothedPivot, rawPivot, pivotAlpha);
    }

    // Dynamic boom pull-in when looking upward so the camera glides over the turret roof instead of hitting the belly.
    float boomDist = glm::mix(m_CamDist, 2.6f, m_ZoomBlend);
    if (camFwd.y > 0.02f) {
        const float minCamY = mechPos.y + 1.8f;
        const float candidateY = m_SmoothedPivot.y - camFwd.y * boomDist;
        if (candidateY < minCamY) {
            boomDist = std::clamp((m_SmoothedPivot.y - minCamY) / camFwd.y, 3.2f, boomDist);
        }
    }

    glm::vec3 camPos = m_SmoothedPivot - camFwd * boomDist;
    camPos.y += m_CamShake * 0.16f;

    // Cast from safely ahead of the Mech along camFwd so the ray never hits the pedestal underneath.
    auto* sceneData = GetEntity().GetSceneData();
    Kite::PhysicsScene* physScene = (sceneData && sceneData->GetRuntimeScene())
        ? sceneData->GetRuntimeScene()->GetPhysicsScene()
        : nullptr;
    const glm::vec3 rayOrigin = m_SmoothedPivot + camFwd * 5.0f;
    bool hitAim = false;
    if (physScene) {
        Kite::PhysicsQueryFilter filter;
        filter.TriggerMode = Kite::QueryTriggerMode::Ignore;
        Kite::RayCastHit hit{};
        if (physScene->CastRay(rayOrigin, camFwd, 220.0f, hit, filter)) {
            m_DesiredAimWorldPos = hit.Position;
            hitAim = true;
        }
    }
    if (!hitAim) {
        m_DesiredAimWorldPos = m_SmoothedPivot + camFwd * 110.0f;
    }
}

void MechRigDemoScript::UpdateReticleHUD(const glm::vec3& camPos, const glm::vec3& camFwd, float fovDeg) {
    const bool hudActive = !AutoDemo && FollowCamera;
    SetUI("hudVisible", hudActive);
    SetUI("gunnerZoom", hudActive && m_GunnerZoom);
    SetUI("targetLocked", TrackTargetMarker);

    const bool reloading = (m_ReloadCooldown > 0.001f);
    SetUI("gunReloading", reloading);
    const float reloadProg = (ReloadTime > 1e-4f)
        ? std::clamp(1.0f - (m_ReloadCooldown / ReloadTime), 0.0f, 1.0f)
        : 1.0f;
    SetUI("reloadProgress", reloadProg);

    const float distM = glm::length(m_ActualAimWorldPos - m_CurrentMuzzleWorld);
    char buf[32]{};
    if (distM >= 199.5f) {
        std::snprintf(buf, sizeof(buf), ">200 m");
    } else {
        std::snprintf(buf, sizeof(buf), "%.0f m", distM);
    }
    SetUI("rangeText", std::string(buf));

    if (reloading) {
        std::snprintf(buf, sizeof(buf), "RELOAD %.1fs", m_ReloadCooldown);
        SetUI("reloadText", std::string(buf));
    } else if (m_WeaponMode == WeaponMode::LaserCutter) {
        SetUI("reloadText", std::string("[2] LASER CUT"));
    } else if (m_WeaponMode == WeaponMode::GravityGun) {
        SetUI("reloadText", std::string("[3] GRAVITY (RMB THROW)"));
    } else if (TrackTargetMarker) {
        SetUI("reloadText", std::string("[1] 120mm HE  LOCK"));
    } else {
        SetUI("reloadText", std::string("[1] 120mm HE READY | [TAB] M1A1"));
    }

    if (!hudActive) {
        SetUI("gunReticleVisible", false);
        return;
    }

    Kite::Entity hudEnt = FindEntityByTag("MechHUD");
    std::shared_ptr<Kite::UIInstance> uiInst;
    if (hudEnt && hudEnt.HasComponent<Kite::UICanvasComponent>()) {
        auto& canvas = hudEnt.GetComponent<Kite::UICanvasComponent>();
        canvas.DataSourceEntityID = GetEntity().GetUUID();
        uiInst = canvas.Instance;
    }

    float aspect = 16.0f / 9.0f;
    if (uiInst) {
        const auto& mapping = uiInst->GetLastMapping();
        if (mapping.IsValid && mapping.ViewportSize.y > 1.0f) {
            aspect = mapping.ViewportSize.x / mapping.ViewportSize.y;
        }
    }

    const glm::vec3 fwd = glm::normalize(camFwd);
    const glm::vec3 right = glm::normalize(glm::cross(fwd, glm::vec3(0.0f, 1.0f, 0.0f)));
    const glm::vec3 up = glm::cross(right, fwd);
    const glm::vec3 toTarget = m_ActualAimWorldPos - camPos;
    const float z = glm::dot(toTarget, fwd);
    const float x = glm::dot(toTarget, right);
    const float y = glm::dot(toTarget, up);
    const float tanHalfFovY = std::tan(glm::radians(std::clamp(fovDeg, 5.0f, 165.0f) * 0.5f));
    const float tanHalfFovX = tanHalfFovY * aspect;

    bool inFront = false;
    float screenU = 0.5f;
    float screenV = 0.5f;
    if (z > 0.25f && tanHalfFovY > 1e-4f && tanHalfFovX > 1e-4f) {
        screenU = 0.5f + 0.5f * (x / (z * tanHalfFovX));
        screenV = 0.5f - 0.5f * (y / (z * tanHalfFovY));
        inFront = (screenU >= 0.02f && screenU <= 0.98f && screenV >= 0.02f && screenV <= 0.98f);
    }

    SetUI("gunReticleVisible", inFront);
    if (inFront && uiInst) {
        if (auto* gunNode = uiInst->FindNodeByID("wt_gun_reticle")) {
            const glm::vec2 nextAnchor(screenU, screenV);
            if (glm::length(gunNode->Transform.AnchorMin - nextAnchor) > 1e-4f ||
                glm::length(gunNode->Transform.AnchoredPosition) > 1e-4f) {
                gunNode->Transform.AnchorMin = nextAnchor;
                gunNode->Transform.AnchorMax = nextAnchor;
                gunNode->Transform.AnchoredPosition = glm::vec2(0.0f);
                uiInst->MarkLayoutDirty();
            }
        }
    }
}

void MechRigDemoScript::OnLateUpdate(Kite::Timestep ts) {
    if (!VehicleControlHub::IsActive(ActiveVehicleRole::Mech)) {
        return;
    }
    if (!FollowCamera || AutoDemo || !HasComponent<Kite::TransformComponent>()) {
        SetUI("hudVisible", false);
        SetUI("gunReticleVisible", false);
        SetUI("gunnerZoom", false);
        return;
    }
    const float dt = std::clamp(ts.GetSeconds(), 0.0f, 0.05f);
    const float angAlpha = (dt > 1e-6f) ? (1.0f - std::exp(-32.0f * dt)) : 1.0f;
    const float distAlpha = (dt > 1e-6f) ? (1.0f - std::exp(-16.0f * dt)) : 1.0f;

    m_RenderCamYawRad = WrapAngleRad(m_RenderCamYawRad + WrapAngleRad(m_CamYawRad - m_RenderCamYawRad) * angAlpha);
    m_RenderCamPitchRad = glm::mix(m_RenderCamPitchRad, m_CamPitchRad, angAlpha);
    m_RenderCamDist = glm::mix(m_RenderCamDist, m_CamDist, distAlpha);
    m_RenderZoomBlend = glm::mix(m_RenderZoomBlend, m_GunnerZoom ? 1.0f : 0.0f, distAlpha);

    const glm::vec3 mechPos = GetComponent<Kite::TransformComponent>().Translation;
    const glm::vec3 renderFwd = DirFromYawPitch(m_RenderCamYawRad, m_RenderCamPitchRad);
    const glm::vec3 orbitPivot = mechPos + glm::vec3(0.0f, 5.2f, 0.0f);
    const glm::vec3 gunnerPivot = mechPos + glm::vec3(0.0f, 4.45f, 0.0f) + m_CurrentBarrelDirWorld * 2.4f;
    const glm::vec3 rawPivot = glm::mix(orbitPivot, gunnerPivot, m_RenderZoomBlend);

    if (!m_CamInitialized || dt <= 1e-6f) {
        m_SmoothedPivot = rawPivot;
        m_CamInitialized = true;
    } else {
        const float pivotAlpha = 1.0f - std::exp(-16.0f * dt);
        m_SmoothedPivot = glm::mix(m_SmoothedPivot, rawPivot, pivotAlpha);
    }

    float boomDist = glm::mix(m_RenderCamDist, 2.6f, m_RenderZoomBlend);
    if (renderFwd.y > 0.02f) {
        const float minCamY = mechPos.y + 1.8f;
        const float candidateY = m_SmoothedPivot.y - renderFwd.y * boomDist;
        if (candidateY < minCamY) {
            boomDist = std::clamp((m_SmoothedPivot.y - minCamY) / renderFwd.y, 3.2f, boomDist);
        }
    }

    glm::vec3 camPos = m_SmoothedPivot - renderFwd * boomDist;
    camPos.y += m_CamShake * 0.16f;

    Kite::Entity camEnt = FindEntityByTag("MainCamera");
    const float currentFov = glm::mix(50.0f, 22.0f, m_RenderZoomBlend);
    if (camEnt && camEnt.HasComponent<Kite::TransformComponent>()) {
        auto& camTc = camEnt.GetComponent<Kite::TransformComponent>();
        camTc.Translation = camPos;
        camTc.Rotation = glm::normalize(glm::quatLookAt(renderFwd, glm::vec3(0.0f, 1.0f, 0.0f)));
        if (camEnt.HasComponent<Kite::CameraComponent>()) {
            camEnt.GetComponent<Kite::CameraComponent>().FOV = currentFov;
        }
    }
    UpdateReticleHUD(camPos, renderFwd, currentFov);
}

void MechRigDemoScript::OnFixedUpdate(Kite::Timestep ts) {
    VehicleControlHub::TickSwitchOnce(++m_TickCounter);
    if (!VehicleControlHub::IsActive(ActiveVehicleRole::Mech)) {
        return;
    }
    const float dt = std::clamp(ts.GetSeconds(), 0.0f, 0.05f);
    const bool blocked = Kite::Input::IsGameplayInputBlocked();
    const bool cursorLocked = (Kite::Input::GetCursorMode() == Kite::CursorMode::Locked);

    if (m_ReloadCooldown > 0.0f) {
        m_ReloadCooldown = std::max(0.0f, m_ReloadCooldown - dt);
        if (m_WasReloading && m_ReloadCooldown <= 0.0f) {
            m_WasReloading = false;
            if (!AutoDemo) {
                PlaySoundCue("audio/cues/SC_Mech_PowerUp.kiteasset", m_CurrentMuzzleWorld, 0.35f, 1.45f);
            }
        }
    }

    // Update camera, mouse aim & gunner zoom inside OnFixedUpdate (Scene ticks OnFixedUpdate/OnLateUpdate).
    UpdateCameraAndAim(dt);

    const bool pDown = !blocked && Kite::Input::IsKeyPressed(Kite::KeyCode::P);
    if (pDown && !m_PrevP) {
        AutoDemo = !AutoDemo;
        ResetAllRigControls();
        ResetGaitState();
        ResetFxState();
        m_VelXZ = glm::vec2(0.0f);
        m_RecoilOffsetCm = 0.0f;
        m_RecoilImpulse = 0.0f;
        m_GunnerZoom = false;
        if (AutoDemo) {
            KITE_INFO("MechRigDemo: Auto Showcase enabled (P: War Thunder Mode, Space: fire, R: reset).");
        } else {
            KITE_INFO("MechRigDemo: War Thunder Mode enabled (Click viewport to lock mouse, LMB/Space: Fire, RMB/V: Zoom).");
        }
    }
    m_PrevP = pDown;

    const bool tDown = !blocked && Kite::Input::IsKeyPressed(Kite::KeyCode::T);
    if (tDown && !m_PrevT) {
        TrackTargetMarker = !TrackTargetMarker;
        KITE_INFO(TrackTargetMarker
            ? "MechRigDemo: Target Lock ON -> Tracking TargetMarker_Aim (T to unlock)."
            : "MechRigDemo: Target Lock OFF -> Manual Mouse Aim (T to lock TargetMarker_Aim).");
    }
    m_PrevT = tDown;

    const bool cDown = !blocked && Kite::Input::IsKeyPressed(Kite::KeyCode::C);
    if (cDown && !m_PrevC) {
        m_Crouching = !m_Crouching;
    }
    m_PrevC = cDown;

    const bool rDown = !blocked && Kite::Input::IsKeyPressed(Kite::KeyCode::R);
    if (rDown && !m_PrevR) {
        if (HasComponent<Kite::TransformComponent>()) {
            auto& tc = GetComponent<Kite::TransformComponent>();
            tc.Translation = m_SpawnPos;
            tc.Rotation = m_SpawnRot;
            m_ChassisYawRad = ExtractYawFromQuat(m_SpawnRot);
            m_TurretYawWorldRad = m_ChassisYawRad;
            m_GunPitchRad = 0.14f;
            m_CamYawRad = m_ChassisYawRad;
            m_CamPitchRad = -0.18f;
            m_RenderCamYawRad = m_CamYawRad;
            m_RenderCamPitchRad = m_CamPitchRad;
            m_RenderCamDist = m_CamDist;
            m_RenderZoomBlend = 0.0f;
            m_SmoothedAimDirWorld = DirFromYawPitch(m_TurretYawWorldRad, m_GunPitchRad);
            m_SmoothedMaxAvoid = 0.0f;
        }
        m_VelXZ = glm::vec2(0.0f);
        m_Crouching = false;
        m_CrouchBlend = 0.0f;
        m_GunnerZoom = false;
        m_ZoomBlend = 0.0f;
        m_TerrainPitch = 0.0f;
        m_TerrainRoll = 0.0f;
        m_LandingBump = 0.0f;
        m_GroundYInitialized = false;
        m_CamInitialized = false;
        m_RecoilOffsetCm = 0.0f;
        m_RecoilImpulse = 0.0f;
        m_ReloadCooldown = 0.0f;
        ResetAllRigControls();
        ResetGaitState();
        ResetFxState();
    }
    m_PrevR = rDown;

    const bool k1Down = !blocked && Kite::Input::IsKeyPressed(Kite::KeyCode::D1);
    const bool k2Down = !blocked && Kite::Input::IsKeyPressed(Kite::KeyCode::D2);
    const bool k3Down = !blocked && Kite::Input::IsKeyPressed(Kite::KeyCode::D3);
    if (k1Down && !m_PrevKey1) { m_WeaponMode = WeaponMode::CannonHE; SetEntityVisible(m_LaserBeamEnt, false); }
    if (k2Down && !m_PrevKey2) { m_WeaponMode = WeaponMode::LaserCutter; }
    if (k3Down && !m_PrevKey3) { m_WeaponMode = WeaponMode::GravityGun; SetEntityVisible(m_LaserBeamEnt, false); }
    m_PrevKey1 = k1Down; m_PrevKey2 = k2Down; m_PrevKey3 = k3Down;

    const bool spaceDown = !blocked && Kite::Input::IsKeyPressed(Kite::KeyCode::Space);
    const bool lmbLockedDown = !blocked && cursorLocked && Kite::Input::IsMouseButtonPressed(Kite::MouseCode::ButtonLeft);
    const bool rmbThrowDown = !blocked && cursorLocked && Kite::Input::IsMouseButtonPressed(Kite::MouseCode::ButtonRight);
    const bool fireHeld = spaceDown || lmbLockedDown;
    const bool firePressed = (spaceDown && !m_PrevSpace) || (lmbLockedDown && !m_PrevLMB);
    const bool rmbThrowPressed = rmbThrowDown && !m_PrevRMB;
    m_PrevSpace = spaceDown;
    m_PrevLMB = lmbLockedDown;
    m_PrevRMB = rmbThrowDown;

    if (m_PrevAutoDemo != AutoDemo) {
        ResetAllRigControls();
        ResetGaitState();
        ResetFxState();
        m_VelXZ = glm::vec2(0.0f);
        m_PrevAutoDemo = AutoDemo;
    }

    const glm::quat kIdentity(1.0f, 0.0f, 0.0f, 0.0f);

    // Smooth exponential return for main-gun barrel recoil kick (both modes).
    if (m_RecoilOffsetCm > 0.05f) {
        SetRigControlTransform("cannon_01_ctrl", glm::vec3(0.0f, m_RecoilOffsetCm, 0.0f), kIdentity);
        m_RecoilOffsetCm *= std::exp(-9.0f * dt);
        if (m_RecoilOffsetCm <= 0.05f) {
            m_RecoilOffsetCm = 0.0f;
            SetRigControlTransform("cannon_01_ctrl", glm::vec3(0.0f), kIdentity);
        }
    }
    if (m_RecoilImpulse > 0.001f) {
        m_RecoilImpulse *= std::exp(-8.5f * dt);
        if (m_RecoilImpulse <= 0.001f) {
            m_RecoilImpulse = 0.0f;
        }
    }

    if (AutoDemo) {
        UpdateAutoDemo(dt);
    } else {
        UpdatePlayableMech(dt);
    }

    if (m_WeaponMode == WeaponMode::CannonHE) {
        SetEntityVisible(m_LaserBeamEnt, false);
        if (firePressed && m_ReloadCooldown <= 0.0f) {
            FireCannon(m_CurrentMuzzleWorld, m_CurrentBarrelDirWorld);
        }
    } else if (m_WeaponMode == WeaponMode::LaserCutter) {
        if (fireHeld) {
            const glm::vec3 beamEnd = m_CurrentMuzzleWorld + m_CurrentBarrelDirWorld * 45.0f;
            glm::vec3 hitPt = beamEnd;
            if (auto* sd = GetEntity().GetSceneData()) {
                if (auto* rt = sd->GetRuntimeScene()) {
                    if (auto* phys = rt->GetPhysicsScene()) {
                        Kite::RayCastHit hit{};
                        if (phys->CastRay(m_CurrentMuzzleWorld, m_CurrentBarrelDirWorld, 45.0f, hit)) {
                            hitPt = hit.Position;
                        }
                    }
                }
            }
            if (m_LaserBeamEnt && m_LaserBeamEnt.HasComponent<Kite::TransformComponent>()) {
                const glm::vec3 delta = hitPt - m_CurrentMuzzleWorld;
                const float len = std::max(0.2f, glm::length(delta));
                const glm::vec3 dir = delta / len;
                auto& btc = m_LaserBeamEnt.GetComponent<Kite::TransformComponent>();
                btc.Translation = m_CurrentMuzzleWorld + dir * (len * 0.5f);
                const glm::vec3 upRef = (std::abs(dir.y) < 0.99f) ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
                btc.Rotation = glm::quatLookAt(-dir, upRef);
                btc.Scale = glm::vec3(0.08f, 0.08f, len);
                SetEntityVisible(m_LaserBeamEnt, true);
            }
            Kite::DestructionFieldDesc cut{};
            cut.Kind = Kite::DestructionFieldKind::CuttingBeam;
            cut.Origin = m_CurrentMuzzleWorld;
            cut.TargetOrDirection = hitPt + m_CurrentBarrelDirWorld * 0.65f;
            cut.Radius = 0.55f;
            cut.StrainMagnitude = 260.0f;
            cut.ForceMagnitude = 9.0f;
            cut.DeltaTime = dt;
            (void)ApplyDestructionField(cut);
        } else {
            SetEntityVisible(m_LaserBeamEnt, false);
        }
    } else if (m_WeaponMode == WeaponMode::GravityGun) {
        SetEntityVisible(m_LaserBeamEnt, false);
        const glm::vec3 holdPos = m_CurrentMuzzleWorld + m_CurrentBarrelDirWorld * 9.5f;
        if (fireHeld) {
            Kite::DestructionFieldDesc pull{};
            pull.Kind = Kite::DestructionFieldKind::GravityVortex;
            pull.Origin = holdPos;
            pull.Radius = 5.5f;
            pull.ForceMagnitude = 26.0f;
            pull.DeltaTime = dt;
            (void)ApplyDestructionField(pull);
        }
        if (rmbThrowPressed) {
            Kite::DestructionFieldDesc throwF{};
            throwF.Kind = Kite::DestructionFieldKind::GravityVortex;
            throwF.Origin = holdPos;
            throwF.TargetOrDirection = m_CurrentBarrelDirWorld;
            throwF.Radius = 7.0f;
            throwF.ForceMagnitude = -30.0f;
            throwF.DeltaTime = dt;
            (void)ApplyDestructionField(throwF);
        }
    }

    UpdateBallisticsAndFx(dt);
}

void MechRigDemoScript::UpdateAutoDemo(float dt) {
    const glm::quat kIdentity(1.0f, 0.0f, 0.0f, 0.0f);
    SetRigControlBool("enable_scene_target", true);
    if (m_TurretServoAudioEnt && m_TurretServoAudioEnt.HasComponent<Kite::AudioSourceComponent>()) {
        m_TurretServoGain = glm::mix(m_TurretServoGain, 0.0f, 1.0f - std::exp(-10.0f * dt));
        auto& asc = m_TurretServoAudioEnt.GetComponent<Kite::AudioSourceComponent>();
        if (m_TurretServoGain <= 0.005f) {
            if (asc.IsPlaying()) asc.Stop();
        } else {
            asc.SetVolume(m_TurretServoGain);
        }
    }

    m_Time += dt;
    m_RecoilTimer += dt;
    if (m_RecoilTimer >= 3.2f) {
        m_RecoilTimer = 0.0f;
        FireCannon(m_CurrentMuzzleWorld, m_CurrentBarrelDirWorld);
    }

    // 1. Body heave/crouch + subtle pitch/roll to flex all 22 hydraulic pistons & 19 jiggle cords
    const float heaveY = (std::sin(m_Time * 1.4f) * 0.5f - 0.5f) * BodySwayAmplitude;
    const float swayX = std::sin(m_Time * 0.7f) * 0.25f;
    const float swayZ = std::cos(m_Time * 0.9f) * 0.20f;
    const float pitchRad = std::sin(m_Time * 1.1f) * glm::radians(4.5f);
    const float rollRad = std::cos(m_Time * 0.8f) * glm::radians(4.0f);
    const glm::quat baseRot = glm::normalize(
        glm::angleAxis(rollRad, glm::vec3(0.0f, 0.0f, 1.0f)) *
        glm::angleAxis(pitchRad, glm::vec3(1.0f, 0.0f, 0.0f)));
    SetRigControlTransform("base_ctrl", glm::vec3(swayX, heaveY, swayZ), baseRot);

    // 2. Turret & main gun tracking TargetMarker_Aim
    if (HasComponent<Kite::TransformComponent>()) {
        const auto& mechTc = GetComponent<Kite::TransformComponent>();
        const auto targetEnt = GetTargetMarkerEntity();
        if (targetEnt && targetEnt.HasComponent<Kite::TransformComponent>()) {
            const auto& tgtTc = targetEnt.GetComponent<Kite::TransformComponent>();
            const glm::vec3 localTarget = glm::inverse(glm::normalize(mechTc.Rotation)) *
                (tgtTc.Translation - mechTc.Translation);
            SetRigControlTransform("cannon_ctrl", localTarget - kCannonCtrlBindOffset, kIdentity);

            const glm::vec3 gunPivotW = mechTc.Translation + glm::normalize(mechTc.Rotation) * kMainGunBindPos;
            const glm::vec3 dirW = glm::normalize(tgtTc.Translation - gunPivotW);
            m_CurrentBarrelDirWorld = dirW;
            m_CurrentGunDirXZ = glm::vec3(SafeNormXZ(glm::vec2(dirW.x, dirW.z), glm::vec2(0.0f, 1.0f)).x,
                                          0.0f,
                                          SafeNormXZ(glm::vec2(dirW.x, dirW.z), glm::vec2(0.0f, 1.0f)).y);
            m_CurrentMuzzleWorld = gunPivotW + dirW * kBarrelLengthM;
        }
    }

    // 3. Alternating diagonal spider-gait stepping
    const float phaseA = std::fmod(m_Time * 1.6f, kTwoPi);
    const float phaseB = std::fmod(phaseA + kPi, kTwoPi);
    auto evalStep = [&](float phase) -> glm::vec3 {
        const float lift = std::max(0.0f, std::sin(phase));
        const float liftSmooth = lift * lift;
        const float stride = std::cos(phase) * 0.35f;
        return glm::vec3(0.0f, liftSmooth * StepHeight, stride);
    };
    const glm::vec3 stepA = evalStep(phaseA);
    const glm::vec3 stepB = evalStep(phaseB);
    SetRigControlTransform(kLegCtrlNames[0], stepA, kIdentity);
    SetRigControlTransform(kLegCtrlNames[3], stepA, kIdentity);
    SetRigControlTransform(kLegCtrlNames[1], stepB, kIdentity);
    SetRigControlTransform(kLegCtrlNames[2], stepB, kIdentity);
}

void MechRigDemoScript::UpdatePlayableMech(float dt) {
    if (!HasComponent<Kite::TransformComponent>()) {
        return;
    }

    const glm::quat kIdentity(1.0f, 0.0f, 0.0f, 0.0f);
    const bool blocked = Kite::Input::IsGameplayInputBlocked();
    auto& tc = GetComponent<Kite::TransformComponent>();

    // Always yield Control Rig turret control to this script in Playable Mode.
    SetRigControlBool("enable_scene_target", false);

    // 1. War Thunder Tank-Style Hull Steering (W/S drive, A/D turn hull independently of turret, Q/E crab-strafe)
    float driveInput = 0.0f;
    float strafeInput = 0.0f;
    float hullTurnInput = 0.0f;
    bool sprinting = false;
    if (!blocked) {
        if (Kite::Input::IsKeyPressed(Kite::KeyCode::W)) driveInput += 1.0f;
        if (Kite::Input::IsKeyPressed(Kite::KeyCode::S)) driveInput -= 1.0f;
        if (Kite::Input::IsKeyPressed(Kite::KeyCode::A)) hullTurnInput += 1.0f;
        if (Kite::Input::IsKeyPressed(Kite::KeyCode::D)) hullTurnInput -= 1.0f;
        if (Kite::Input::IsKeyPressed(Kite::KeyCode::E)) strafeInput += 1.0f;
        if (Kite::Input::IsKeyPressed(Kite::KeyCode::Q)) strafeInput -= 1.0f;
        sprinting = Kite::Input::IsKeyPressed(Kite::KeyCode::LeftShift) ||
                    Kite::Input::IsKeyPressed(Kite::KeyCode::RightShift);
    }

    const float turnRateRad = glm::radians(std::max(10.0f, TurnSpeedDeg));
    m_ChassisYawRad = WrapAngleRad(m_ChassisYawRad + hullTurnInput * turnRateRad * dt);
    const glm::quat chassisRot = glm::angleAxis(m_ChassisYawRad, glm::vec3(0.0f, 1.0f, 0.0f));
    const glm::quat invChassisRot = glm::inverse(chassisRot);

    const glm::vec2 hullFwdXZ(std::sin(m_ChassisYawRad), std::cos(m_ChassisYawRad));
    const glm::vec2 hullRightXZ(-hullFwdXZ.y, hullFwdXZ.x);
    glm::vec2 moveDirXZ = hullFwdXZ * driveInput + hullRightXZ * strafeInput;
    const float moveLen = glm::length(moveDirXZ);
    float targetSpeed = sprinting ? SprintSpeed : MoveSpeed;
    if (m_Crouching) {
        targetSpeed *= 0.62f;
    }
    const glm::vec2 desiredVelXZ = (moveLen > 1e-4f)
        ? (moveDirXZ / moveLen) * targetSpeed
        : glm::vec2(0.0f);
    const float velRate = (moveLen > 1e-4f) ? 9.0f : 11.0f;
    m_VelXZ = glm::mix(m_VelXZ, desiredVelXZ, 1.0f - std::exp(-velRate * dt));
    const float speedXZ = glm::length(m_VelXZ);

    tc.Translation.x = std::clamp(tc.Translation.x + m_VelXZ.x * dt, -kFloorClampXZ, kFloorClampXZ);
    tc.Translation.z = std::clamp(tc.Translation.z + m_VelXZ.y * dt, -kFloorClampXZ, kFloorClampXZ);
    tc.Rotation = chassisRot;

    // 2. World-Pinned 4-Leg Spider Gait + Ramp/Step Ground Following
    std::array<glm::vec3, 4> idealGroundPos{};
    std::array<glm::vec3, 4> idealGroundNorm{};
    glm::vec2 leadXZ = m_VelXZ * 0.28f;
    const float leadLen = glm::length(leadXZ);
    if (leadLen > 0.95f) {
        leadXZ *= (0.95f / leadLen);
    }

    float avgGroundY = 0.0f;
    for (size_t i = 0; i < 4; ++i) {
        const glm::vec3 idealOffsetWorld = chassisRot * glm::vec3(kBindAnklePos[i].x, 0.0f, kBindAnklePos[i].z);
        const glm::vec2 sampleXZ(tc.Translation.x + idealOffsetWorld.x + leadXZ.x,
                                 tc.Translation.z + idealOffsetWorld.z + leadXZ.y);
        SampleGround(sampleXZ, tc.Translation.y, idealGroundPos[i], idealGroundNorm[i]);
        avgGroundY += idealGroundPos[i].y * 0.25f;

        if (!m_Legs[i].Initialized) {
            const glm::vec2 initXZ(tc.Translation.x + idealOffsetWorld.x, tc.Translation.z + idealOffsetWorld.z);
            glm::vec3 initHit(0.0f);
            glm::vec3 initNorm(0.0f, 1.0f, 0.0f);
            SampleGround(initXZ, tc.Translation.y, initHit, initNorm);
            m_Legs[i].PlantedWorldPos = initHit;
            m_Legs[i].CurrentWorldPos = initHit;
            m_Legs[i].StepStartPos = initHit;
            m_Legs[i].StepTargetPos = initHit;
            m_Legs[i].GroundNormal = initNorm;
            m_Legs[i].KneeDuckOffset = glm::vec3(0.0f);
            m_Legs[i].IsStepping = false;
            m_Legs[i].StepProgress = 0.0f;
            m_Legs[i].Initialized = true;
        }
    }

    bool anyStepping = false;
    for (const auto& leg : m_Legs) {
        if (leg.IsStepping) {
            anyStepping = true;
            break;
        }
    }

    if (!anyStepping) {
        constexpr std::array<std::array<int, 2>, 2> kPairs = {{{{ 0, 3 }}, {{ 1, 2 }}}};
        std::array<float, 2> pairErr = { 0.0f, 0.0f };
        for (int p = 0; p < 2; ++p) {
            for (int legIdx : kPairs[p]) {
                const glm::vec2 d(
                    idealGroundPos[legIdx].x - m_Legs[legIdx].PlantedWorldPos.x,
                    idealGroundPos[legIdx].z - m_Legs[legIdx].PlantedWorldPos.z);
                pairErr[p] = std::max(pairErr[p], glm::length(d));
            }
        }

        const int bestPair = (pairErr[0] >= pairErr[1]) ? 0 : 1;
        const float triggerDist = (speedXZ < 0.25f && std::abs(hullTurnInput) < 0.1f && bestPair != m_LastSteppedPair)
            ? 0.35f
            : std::max(0.4f, StepTriggerDistance);

        if (pairErr[bestPair] > triggerDist) {
            for (int legIdx : kPairs[bestPair]) {
                auto& leg = m_Legs[legIdx];
                leg.IsStepping = true;
                leg.StepProgress = 0.0f;
                leg.StepStartPos = leg.PlantedWorldPos;
                leg.StepTargetPos = idealGroundPos[legIdx];
                leg.GroundNormal = idealGroundNorm[legIdx];
            }
            m_LastSteppedPair = bestPair;
        }
    }

    const float effectiveStepDur = std::clamp(
        sprinting ? (StepDuration * 0.78f) : StepDuration, 0.12f, 0.6f);
    for (size_t i = 0; i < 4; ++i) {
        auto& leg = m_Legs[i];
        if (leg.IsStepping) {
            leg.StepProgress += dt / effectiveStepDur;
            if (leg.StepProgress < 0.55f) {
                leg.StepTargetPos = glm::mix(leg.StepTargetPos, idealGroundPos[i], 1.0f - std::exp(-12.0f * dt));
                leg.GroundNormal = idealGroundNorm[i];
            }
            const float t = std::clamp(leg.StepProgress, 0.0f, 1.0f);
            const float s = t * t * (3.0f - 2.0f * t);
            const float arcY = std::sin(kPi * t) * StepHeight;
            leg.CurrentWorldPos = glm::mix(leg.StepStartPos, leg.StepTargetPos, s);
            leg.CurrentWorldPos.y += arcY;
            if (leg.StepProgress >= 1.0f) {
                leg.IsStepping = false;
                leg.StepProgress = 0.0f;
                leg.PlantedWorldPos = leg.StepTargetPos;
                leg.CurrentWorldPos = leg.StepTargetPos;
                m_LandingBump = -0.07f;
                PlaySoundCue("audio/cues/SC_Mech_Step.kiteasset", leg.PlantedWorldPos, sprinting ? 1.15f : 0.90f, 1.0f);
                if (auto* sd = GetEntity().GetSceneData()) {
                    if (auto* rt = sd->GetRuntimeScene()) {
                        rt->GetVFXSystem().SpawnTransientEffectByAsset(
                            Kite::UUID(7300000000006000004ULL),
                            "vfx/VFX_FootstepDust.kiteasset",
                            leg.PlantedWorldPos + leg.GroundNormal * 0.05f,
                            QuatFromUpY(leg.GroundNormal),
                            glm::vec3(1.0f),
                            5,
                            ++m_VfxSeedCounter,
                            rt->GetPhysicsScene());
                    }
                }
            }
        } else {
            leg.CurrentWorldPos = leg.PlantedWorldPos;
        }
    }

    if (!m_GroundYInitialized) {
        m_SmoothedGroundY = avgGroundY;
        m_GroundYInitialized = true;
    } else {
        m_SmoothedGroundY = glm::mix(m_SmoothedGroundY, avgGroundY, 1.0f - std::exp(-6.5f * dt));
    }
    tc.Translation.y = m_SmoothedGroundY + 0.300651f;

    const float frontY = 0.5f * (m_Legs[0].CurrentWorldPos.y + m_Legs[1].CurrentWorldPos.y);
    const float backY  = 0.5f * (m_Legs[2].CurrentWorldPos.y + m_Legs[3].CurrentWorldPos.y);
    const float leftY  = 0.5f * (m_Legs[0].CurrentWorldPos.y + m_Legs[2].CurrentWorldPos.y);
    const float rightY = 0.5f * (m_Legs[1].CurrentWorldPos.y + m_Legs[3].CurrentWorldPos.y);
    const float targetTerrainPitch = std::clamp(
        -std::atan2(frontY - backY, 8.21f), glm::radians(-22.0f), glm::radians(22.0f));
    const float targetTerrainRoll = std::clamp(
        -std::atan2(leftY - rightY, 5.98f), glm::radians(-18.0f), glm::radians(18.0f));
    const float slopeAlpha = 1.0f - std::exp(-5.0f * dt);
    m_TerrainPitch = glm::mix(m_TerrainPitch, targetTerrainPitch, slopeAlpha);
    m_TerrainRoll  = glm::mix(m_TerrainRoll, targetTerrainRoll, slopeAlpha);

    for (size_t i = 0; i < 4; ++i) {
        const glm::vec3 footTargetWorld = m_Legs[i].CurrentWorldPos + glm::vec3(0.0f, kBindAnklePos[i].y, 0.0f);
        const glm::vec3 localFoot = invChassisRot * (footTargetWorld - tc.Translation);
        glm::vec3 ctrlDelta = localFoot - kBindAnklePos[i];
        const float horizLen = glm::length(glm::vec2(ctrlDelta.x, ctrlDelta.z));
        if (horizLen > 1.75f) {
            const float scale = 1.75f / horizLen;
            ctrlDelta.x *= scale;
            ctrlDelta.z *= scale;
        }
        ctrlDelta.y = std::clamp(ctrlDelta.y, -1.4f, 2.0f);
        SetRigControlTransform(kLegCtrlNames[i], ctrlDelta, kIdentity);
    }

    // Update body suspension offsets before aiming so gunPivotWorld matches the crouched/walking barrel height.
    m_CrouchBlend = glm::mix(m_CrouchBlend, m_Crouching ? 1.0f : 0.0f, 1.0f - std::exp(-8.0f * dt));
    m_LandingBump *= std::exp(-9.0f * dt);
    m_WalkBobPhase += dt * (2.5f + speedXZ * 1.4f);
    const float walkRatio = std::clamp(speedXZ / std::max(0.5f, MoveSpeed), 0.0f, 1.0f);
    const float walkBobY = std::sin(m_WalkBobPhase) * 0.06f * walkRatio;
    const float bodyYOffset = -m_CrouchBlend * CrouchDepth + walkBobY + m_LandingBump;

    // 3. War Thunder Heavy Turret Traverse + Gun Elevation + Barrel-Over-Leg Avoidance
    glm::vec3 targetWorld = m_DesiredAimWorldPos;
    if (TrackTargetMarker) {
        const auto targetEnt = GetTargetMarkerEntity();
        if (targetEnt && targetEnt.HasComponent<Kite::TransformComponent>()) {
            targetWorld = targetEnt.GetComponent<Kite::TransformComponent>().Translation;
        }
    }

    const glm::vec3 gunPivotWorld = tc.Translation + chassisRot * (kMainGunBindPos + glm::vec3(0.0f, bodyYOffset, 0.0f));
    const glm::vec3 toTargetWorld = targetWorld - gunPivotWorld;
    const float toTargetLen = glm::length(toTargetWorld);
    const float rawDesiredYaw = (std::isfinite(toTargetLen) && toTargetLen > 1e-4f)
        ? std::atan2(toTargetWorld.x, toTargetWorld.z)
        : m_TurretYawWorldRad;
    const float ballisticPitch = SolveBallisticPitchRad(
        gunPivotWorld, targetWorld, kBarrelLengthM, MuzzleVelocity, ShellGravity);
    const glm::vec3 rawDesiredDirWorld = (std::isfinite(toTargetLen) && toTargetLen > 1e-4f)
        ? DirFromYawPitch(rawDesiredYaw, ballisticPitch)
        : m_CurrentBarrelDirWorld;

    // Smooth desired aim direction so raycast distance jumps (ground <-> ramp <-> sky) never snap the turret.
    const float aimDirAlpha = 1.0f - std::exp(-18.0f * dt);
    m_SmoothedAimDirWorld = glm::normalize(glm::mix(m_SmoothedAimDirWorld, rawDesiredDirWorld, aimDirAlpha));

    const float desiredYawWorld = std::atan2(m_SmoothedAimDirWorld.x, m_SmoothedAimDirWorld.z);
    const float maxTraverseRad = glm::radians(std::max(10.0f, TurretTraverseDegPerSec)) * dt;
    const float yawErr = WrapAngleRad(desiredYawWorld - m_TurretYawWorldRad);
    const float yawStep = std::clamp(yawErr * (1.0f - std::exp(-10.0f * dt)), -maxTraverseRad, maxTraverseRad);
    m_TurretYawWorldRad = WrapAngleRad(m_TurretYawWorldRad + yawStep);

    // Barrel-over-leg knee ducking & hip depression guard in hull-local space.
    // Use desiredPitchRaw (NOT m_GunPitchRad) + smoothed maxAvoid to break any pitch oscillation feedback loop.
    const glm::vec3 turretLocalFwd = invChassisRot * glm::vec3(
        std::sin(m_TurretYawWorldRad), 0.0f, std::cos(m_TurretYawWorldRad));
    const glm::vec2 localGunXZ = SafeNormXZ(glm::vec2(turretLocalFwd.x, turretLocalFwd.z), glm::vec2(0.0f, 1.0f));
    const float desiredPitchRaw = std::asin(std::clamp(m_SmoothedAimDirWorld.y, -1.0f, 1.0f));
    const float lowPitch = std::clamp((0.24f - std::sin(desiredPitchRaw)) / 0.34f, 0.0f, 1.0f);
    float maxAvoid = 0.0f;
    for (size_t i = 0; i < 4; ++i) {
        glm::vec3 targetPvOffset(0.0f);
        if (BarrelAvoidance) {
            const glm::vec2 legXZ = SafeNormXZ(
                glm::vec2(kBindAnklePos[i].x, kBindAnklePos[i].z), glm::vec2(0.0f, 1.0f));
            const float align = glm::dot(localGunXZ, legXZ);
            const float avoid = SmoothStep01(0.72f, 0.96f, align) * lowPitch;
            maxAvoid = std::max(maxAvoid, avoid);
            targetPvOffset = glm::vec3(legXZ.x * 0.55f * avoid, -1.05f * avoid, legXZ.y * 0.55f * avoid);
        }
        m_Legs[i].KneeDuckOffset = glm::mix(m_Legs[i].KneeDuckOffset, targetPvOffset, 1.0f - std::exp(-10.0f * dt));
        SetRigControlTransform(kLegPvNames[i], m_Legs[i].KneeDuckOffset, kIdentity);
    }

    m_SmoothedMaxAvoid = glm::mix(m_SmoothedMaxAvoid, maxAvoid, 1.0f - std::exp(-8.0f * dt));
    const float minPitchRad = glm::radians(-10.0f + 9.0f * m_SmoothedMaxAvoid);
    const float maxPitchRad = glm::radians(38.0f);
    const float desiredPitchClamped = std::clamp(desiredPitchRaw, minPitchRad, maxPitchRad);
    const float maxElevRad = glm::radians(std::max(10.0f, GunElevationDegPerSec)) * dt;
    const float pitchErr = desiredPitchClamped - m_GunPitchRad;
    const float pitchStep = std::clamp(pitchErr * (1.0f - std::exp(-10.0f * dt)), -maxElevRad, maxElevRad);
    m_GunPitchRad = std::clamp(m_GunPitchRad + pitchStep, minPitchRad, maxPitchRad);

    // Drive spatialized hydraulic turret traverse servo audio proportionally to slew rate.
    if (m_TurretServoAudioEnt && m_TurretServoAudioEnt.HasComponent<Kite::AudioSourceComponent>()) {
        if (m_TurretServoAudioEnt.HasComponent<Kite::TransformComponent>()) {
            m_TurretServoAudioEnt.GetComponent<Kite::TransformComponent>().Translation = gunPivotWorld;
        }
        const float slewRateRadSec = (dt > 1e-5f) ? (std::abs(yawStep) + std::abs(pitchStep)) / dt : 0.0f;
        const float targetGain = SmoothStep01(0.06f, 0.45f, slewRateRadSec) * 0.42f;
        m_TurretServoGain = glm::mix(m_TurretServoGain, targetGain, 1.0f - std::exp(-10.0f * dt));
        auto& asc = m_TurretServoAudioEnt.GetComponent<Kite::AudioSourceComponent>();
        if (m_TurretServoGain > 0.01f) {
            if (!asc.IsPlaying()) {
                asc.Play();
            }
            asc.SetVolume(m_TurretServoGain);
            asc.SetPitch(0.85f + 0.35f * std::clamp(slewRateRadSec / 1.4f, 0.0f, 1.0f));
        } else if (m_TurretServoGain <= 0.005f && asc.IsPlaying()) {
            asc.Stop();
        }
    }

    m_CurrentBarrelDirWorld = DirFromYawPitch(m_TurretYawWorldRad, m_GunPitchRad);
    const glm::vec2 gunXZ = SafeNormXZ(
        glm::vec2(m_CurrentBarrelDirWorld.x, m_CurrentBarrelDirWorld.z),
        glm::vec2(std::sin(m_TurretYawWorldRad), std::cos(m_TurretYawWorldRad)));
    m_CurrentGunDirXZ = glm::vec3(gunXZ.x, 0.0f, gunXZ.y);
    m_CurrentMuzzleWorld = gunPivotWorld + m_CurrentBarrelDirWorld * kBarrelLengthM;

    // Drive cannon_ctrl along the slewed barrel direction so Control Rig rotates turret_base & main_gun smoothly.
    const glm::vec3 localSlewedAim = invChassisRot *
        ((gunPivotWorld + m_CurrentBarrelDirWorld * 12.0f) - tc.Translation);
    const glm::vec3 recoilMuzzleKick(0.0f, 0.35f * m_RecoilImpulse, 0.0f);
    SetRigControlTransform("cannon_ctrl", (localSlewedAim - kCannonCtrlBindOffset) + recoilMuzzleKick, kIdentity);

    // Predict exact parabolic impact point along the current slewed barrel trajectory for the green HUD circle.
    auto* sceneData = GetEntity().GetSceneData();
    Kite::PhysicsScene* physScene = (sceneData && sceneData->GetRuntimeScene())
        ? sceneData->GetRuntimeScene()->GetPhysicsScene()
        : nullptr;
    const float zeroRangeDist = std::clamp(glm::length(targetWorld - m_CurrentMuzzleWorld), 15.0f, 220.0f);
    m_TraceRefreshAccum += dt;
    const bool traceCacheValid =
        m_LastTraceZeroRange > 0.0f &&
        m_TraceRefreshAccum < 0.05f &&
        glm::length(m_CurrentMuzzleWorld - m_LastTraceMuzzlePos) < 0.005f &&
        glm::dot(m_CurrentBarrelDirWorld, m_LastTraceBarrelDir) > 0.999999f &&
        std::abs(zeroRangeDist - m_LastTraceZeroRange) < 0.05f;
    if (!traceCacheValid) {
        m_ActualAimWorldPos = TraceBallisticImpact(
            physScene,
            m_CurrentMuzzleWorld,
            m_CurrentBarrelDirWorld,
            MuzzleVelocity,
            ShellGravity,
            zeroRangeDist,
            GetTargetMarkerEntity());
        m_LastTraceMuzzlePos = m_CurrentMuzzleWorld;
        m_LastTraceBarrelDir = m_CurrentBarrelDirWorld;
        m_LastTraceZeroRange = zeroRangeDist;
        m_TraceRefreshAccum = 0.0f;
    }

    // 4. Body Suspension (Terrain Slope + Directional Recoil Kick applied with precomputed bodyYOffset)
    const glm::vec3 localRecoilVec = invChassisRot * glm::vec3(m_RecoilDirXZ.x, 0.0f, m_RecoilDirXZ.y);
    const glm::vec2 localRecoilDirXZ = SafeNormXZ(
        glm::vec2(localRecoilVec.x, localRecoilVec.z), glm::vec2(0.0f, 1.0f));
    const glm::vec3 recoilBodyOffset(
        -localRecoilDirXZ.x * 0.28f * m_RecoilImpulse,
        bodyYOffset,
        -localRecoilDirXZ.y * 0.28f * m_RecoilImpulse);

    const glm::vec3 localRecoilAxis(-localRecoilDirXZ.y, 0.0f, localRecoilDirXZ.x);
    const glm::quat recoilPitchQ = glm::angleAxis(
        glm::radians(-5.5f * m_RecoilImpulse), glm::normalize(localRecoilAxis));
    const glm::quat terrainQ = glm::normalize(
        glm::angleAxis(m_TerrainRoll, glm::vec3(0.0f, 0.0f, 1.0f)) *
        glm::angleAxis(m_TerrainPitch, glm::vec3(1.0f, 0.0f, 0.0f)));
    SetRigControlTransform("base_ctrl", recoilBodyOffset, glm::normalize(recoilPitchQ * terrainQ));
}

KITE_REGISTER_SCRIPT(MechRigDemoScript)
