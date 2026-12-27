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

#include "AbramsTankScript.hpp"
#include "VehicleControlHub.hpp"

#include <Kite/AudioComponents.hpp>
#include <Kite/CameraComponents.hpp>
#include <Kite/Components.hpp>
#include <Kite/Input.hpp>
#include <Kite/KeyCodes.hpp>
#include <Kite/LightingComponents.hpp>
#include <Kite/Log.hpp>
#include <Kite/PhysicsComponents.hpp>
#include <Kite/PhysicsScene.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneVFXSystem.hpp>
#include <Kite/UIComponents.hpp>
#include <Kite/VFXComponents.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <string>

namespace {
    constexpr float kPi = 3.14159265359f;
    constexpr float kTwoPi = 6.28318530718f;
    constexpr float kTankMassKg = 60000.0f;
    constexpr float kGravity = 9.81f;
    constexpr float kRoadWheelRadiusM = 0.4021f;
    constexpr float kTrackHalfWidthM = 1.4336f;

    // Exact road-wheel local (x=forward, z=right) positions in meters from M1A1Abrams_Skeleton.kiteasset
    // (after FBX_Node_0 -90° X rotation & 0.01 cm->m scale).
    constexpr std::array<glm::vec2, 7> kLeftRoadWheelsXZ = {{
        {  2.3782f, -1.4336f }, // lf_wheel_02
        {  1.4829f, -1.4336f }, // lf_wheel_03
        {  0.7313f, -1.4336f }, // lf_wheel_04
        { -0.0194f, -1.4336f }, // lf_wheel_05
        { -0.7487f, -1.4336f }, // lf_wheel_06
        { -1.4951f, -1.4336f }, // lf_wheel_07
        { -2.2567f, -1.4336f }, // lf_wheel_08
    }};

    constexpr std::array<glm::vec2, 7> kRightRoadWheelsXZ = {{
        {  2.2024f,  1.4336f }, // rt_wheel_02
        {  1.3354f,  1.4336f }, // rt_wheel_03
        {  0.5381f,  1.4336f }, // rt_wheel_04
        { -0.2126f,  1.4336f }, // rt_wheel_05
        { -0.9648f,  1.4336f }, // rt_wheel_06
        { -1.7243f,  1.4336f }, // rt_wheel_07
        { -2.4499f,  1.4336f }, // rt_wheel_08
    }};

    constexpr std::array<const char*, 7> kLeftSuspCtrls = {{
        "lf_susp_02_ctrl", "lf_susp_03_ctrl", "lf_susp_04_ctrl", "lf_susp_05_ctrl",
        "lf_susp_06_ctrl", "lf_susp_07_ctrl", "lf_susp_08_ctrl"
    }};
    constexpr std::array<const char*, 7> kRightSuspCtrls = {{
        "rt_susp_02_ctrl", "rt_susp_03_ctrl", "rt_susp_04_ctrl", "rt_susp_05_ctrl",
        "rt_susp_06_ctrl", "rt_susp_07_ctrl", "rt_susp_08_ctrl"
    }};
    constexpr std::array<const char*, 9> kLeftWheelCtrls = {{
        "lf_wheel_01_ctrl", "lf_wheel_02_ctrl", "lf_wheel_03_ctrl", "lf_wheel_04_ctrl",
        "lf_wheel_05_ctrl", "lf_wheel_06_ctrl", "lf_wheel_07_ctrl", "lf_wheel_08_ctrl",
        "lf_wheel_09_ctrl"
    }};
    constexpr std::array<const char*, 9> kRightWheelCtrls = {{
        "rt_wheel_01_ctrl", "rt_wheel_02_ctrl", "rt_wheel_03_ctrl", "rt_wheel_04_ctrl",
        "rt_wheel_05_ctrl", "rt_wheel_06_ctrl", "rt_wheel_07_ctrl", "rt_wheel_08_ctrl",
        "rt_wheel_09_ctrl"
    }};

    // Turret & gun pivot offsets in tank-local Y-up meters (forward = +X, right = +Z, up = +Y).
    constexpr glm::vec3 kTurretLocalPos{ 0.4962f, 1.5256f, 0.0094f };
    constexpr glm::vec3 kGunPivotFromTurret{ 1.3282f, 0.3680f, 0.0656f };
    constexpr float kBarrelTipFromGunPivotM = 4.0815f; // +5.9059 - 1.8244

    // Suspension raycast setup (mount height inside hull, shooting down).
    constexpr float kSuspMountY = 0.90f;
    constexpr float kSuspRestLen = 1.02f; // At y=0 (hitDist=0.90m), equilibrium compression = 0.12m
    constexpr float kSuspMaxRayLen = 1.12f;
    constexpr float kWeightPerWheel = (kTankMassKg * kGravity) / 14.0f;
    constexpr float kSpringStiffness = kWeightPerWheel / 0.12f; // ~350,357 N/m
    constexpr float kMassPerWheel = kTankMassKg / 14.0f;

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

    float ExtractYawFromForwardX(const glm::quat& q) {
        const glm::vec3 fwd = glm::normalize(q * glm::vec3(1.0f, 0.0f, 0.0f));
        return std::atan2(fwd.x, fwd.z);
    }

    glm::vec3 DirFromYawPitch(float yawRad, float pitchRad) {
        const float cosP = std::cos(pitchRad);
        return glm::normalize(glm::vec3(
            std::sin(yawRad) * cosP,
            std::sin(pitchRad),
            std::cos(yawRad) * cosP));
    }

    glm::quat QuatFromUpY(const glm::vec3& dir) {
        const float len = glm::length(dir);
        if (!std::isfinite(len) || len < 1e-4f) {
            return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        }
        const glm::vec3 d = dir / len;
        const float dt = glm::clamp(glm::dot(glm::vec3(0.0f, 1.0f, 0.0f), d), -1.0f, 1.0f);
        if (dt > 0.9999f) return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        if (dt < -0.9999f) return glm::angleAxis(kPi, glm::vec3(1.0f, 0.0f, 0.0f));
        const glm::vec3 axis = glm::normalize(glm::cross(glm::vec3(0.0f, 1.0f, 0.0f), d));
        return glm::normalize(glm::angleAxis(std::acos(dt), axis));
    }
} // namespace

void AbramsTankScript::RegisterFields(Kite::ScriptFieldRegistry& reg) {
    reg.AddField("FollowCamera", &AbramsTankScript::FollowCamera, "Drive MainCamera when M1A1 Abrams is active");
    reg.AddField("MaxForwardSpeed", &AbramsTankScript::MaxForwardSpeed, 2.0f, 30.0f, "Max forward speed (m/s)");
    reg.AddField("MaxReverseSpeed", &AbramsTankScript::MaxReverseSpeed, 1.0f, 15.0f, "Max reverse speed (m/s)");
    reg.AddField("EngineForceN", &AbramsTankScript::EngineForceN, 50000.0f, 800000.0f, "Peak track drive force (N)");
    reg.AddField("TurnTorqueNm", &AbramsTankScript::TurnTorqueNm, 80000.0f, 1200000.0f, "Cross-drive turn torque (N*m)");
    reg.AddField("TurretTraverseDegPerSec", &AbramsTankScript::TurretTraverseDegPerSec, 10.0f, 120.0f, "Turret slew rate (deg/s)");
    reg.AddField("GunElevationDegPerSec", &AbramsTankScript::GunElevationDegPerSec, 5.0f, 90.0f, "Gun elevation rate (deg/s)");
    reg.AddField("ReloadTime", &AbramsTankScript::ReloadTime, 0.3f, 8.0f, "Main gun reload time (s)");
    reg.AddField("MuzzleVelocity", &AbramsTankScript::MuzzleVelocity, 40.0f, 300.0f, "120mm shell speed (m/s)");
    reg.AddField("RecoilKickCm", &AbramsTankScript::RecoilKickCm, 0.0f, 60.0f, "Barrel recoil travel (cm)");
    reg.AddField("CameraDistance", &AbramsTankScript::CameraDistance, 7.0f, 26.0f, "Default chase camera distance (m)");
}

void AbramsTankScript::OnCreate() {
    VehicleControlHub::ResetToDefault();
    m_TickCounter = 0ull;
    m_LeftSuspM.fill(0.0f);
    m_RightSuspM.fill(0.0f);
    m_LeftWheelAngleRad = 0.0f;
    m_RightWheelAngleRad = 0.0f;
    m_TurretYawLocalRad = 0.0f;
    m_GunPitchLocalRad = 0.04f;
    m_ReloadCooldown = 0.0f;
    m_WasReloading = false;
    m_RecoilOffsetCm = 0.0f;
    m_MuzzleFlashTimer = 0.0f;
    m_CamShake = 0.0f;
    m_GunnerZoom = false;
    m_CamInitialized = false;
    m_CamDist = std::clamp(CameraDistance, 7.0f, 26.0f);
    m_RenderCamDist = m_CamDist;
    m_RenderZoomBlend = 0.0f;
    m_FxPoolReady = false;
    m_MuzzleFlashEnt = {};
    for (auto& s : m_Shells) s = ActiveShell{};

    if (HasComponent<Kite::TransformComponent>()) {
        const auto& tc = GetComponent<Kite::TransformComponent>();
        m_SpawnPos = tc.Translation;
        m_SpawnRot = glm::normalize(tc.Rotation);
    }
    const float spawnYawWorld = ExtractYawFromForwardX(m_SpawnRot);
    m_TurretYawWorldTargetRad = spawnYawWorld;
    m_GunPitchWorldTargetRad = 0.04f;
    m_CamYawRad = spawnYawWorld;
    m_CamPitchRad = -0.16f;
    m_RenderCamYawRad = m_CamYawRad;
    m_RenderCamPitchRad = m_CamPitchRad;
    m_CurrentBarrelDirWorld = DirFromYawPitch(spawnYawWorld, 0.04f);
    m_DesiredAimWorldPos = m_SpawnPos + m_CurrentBarrelDirWorld * 40.0f + glm::vec3(0.0f, 2.0f, 0.0f);
    m_ActualAimWorldPos = m_DesiredAimWorldPos;
    m_CurrentMuzzleWorld = m_SpawnPos + glm::vec3(0.0f, 1.9f, 0.0f) + m_CurrentBarrelDirWorld * 5.5f;

    EnsureFxPool();
    KITE_INFO("AbramsTankScript ready: WASD Drive/Pivot | Mouse Aim | LMB/Space Fire 120mm | RMB/V Zoom | TAB Switch to Mech | R Reset");
}

Kite::Entity AbramsTankScript::FindEntityByTag(const char* tag) const {
    auto* sceneData = GetEntity().GetSceneData();
    if (!sceneData || !tag) return {};
    auto& registry = sceneData->GetRegistry();
    for (auto ent : registry.view<Kite::TagComponent>()) {
        if (registry.get<Kite::TagComponent>(ent).Tag == tag) {
            return Kite::Entity(ent, sceneData);
        }
    }
    return {};
}

void AbramsTankScript::SetEntityVisible(Kite::Entity ent, bool visible) const {
    if (!ent) return;
    if (ent.HasComponent<Kite::EntityStateComponent>()) {
        auto& es = ent.GetComponent<Kite::EntityStateComponent>();
        es.VisibleSelf = visible;
        es.VisibleInHierarchy = visible;
    }
    if (ent.HasComponent<Kite::PointLightComponent>()) {
        ent.GetComponent<Kite::PointLightComponent>().Intensity = visible ? 14.0f : 0.0f;
    }
    if (ent.HasComponent<Kite::VFXComponent>()) {
        auto& vfx = ent.GetComponent<Kite::VFXComponent>();
        vfx.Visible = visible;
        vfx.Active = visible;
    }
}

void AbramsTankScript::EnsureFxPool() {
    if (m_FxPoolReady) return;
    auto* sceneData = GetEntity().GetSceneData();
    if (!sceneData || !sceneData->CanMutate()) return;

    std::shared_ptr<Kite::RHI::RHIMesh> shellRhiMesh;
    std::shared_ptr<const Kite::KiteMeshSource> shellSource;
    std::string shellAssetPath = "models/CannonShell.kiteasset";
    bool hasTemplateMat = false;
    Kite::MaterialComponent templateMat{};
    Kite::Entity shellTemplate = FindEntityByTag("CannonShellTemplate");
    if (shellTemplate && shellTemplate.HasComponent<Kite::MeshInstance3D>()) {
        const auto& srcMesh = shellTemplate.GetComponent<Kite::MeshInstance3D>();
        shellRhiMesh = srcMesh.RHIMeshAsset;
        shellSource = srcMesh.Source;
        if (!srcMesh.AssetPath.empty()) shellAssetPath = srcMesh.AssetPath;
    }
    if (shellTemplate && shellTemplate.HasComponent<Kite::MaterialComponent>()) {
        templateMat = shellTemplate.GetComponent<Kite::MaterialComponent>();
        hasTemplateMat = true;
    }

    m_MuzzleFlashEnt = sceneData->CreateEntity("M1A1_MuzzleFlashLight");
    if (m_MuzzleFlashEnt) {
        auto& pl = m_MuzzleFlashEnt.AddComponent<Kite::PointLightComponent>(glm::vec3(1.0f, 0.72f, 0.28f), 14.0f, 14.0f, 1.5f);
        pl.Shadows.CastShadows = false;
        SetEntityVisible(m_MuzzleFlashEnt, false);
    }

    for (size_t i = 0; i < m_Shells.size(); ++i) {
        auto ent = sceneData->CreateEntity("M1A1_Shell_" + std::to_string(i));
        if (ent) {
            auto& mesh = ent.AddComponent<Kite::MeshInstance3D>(
                shellAssetPath, 3, 1.0f,
                glm::vec4(0.85f, 0.65f, 0.25f, 1.0f),
                glm::vec4(0.25f, 0.22f, 0.18f, 1.0f));
            if (shellRhiMesh) mesh.RHIMeshAsset = shellRhiMesh;
            if (shellSource) mesh.Source = shellSource;
            mesh.CastRTShadows = false;
            mesh.ReceiveDecals = false;
            if (hasTemplateMat) {
                ent.AddComponent<Kite::MaterialComponent>(templateMat);
            }
            auto& vfx = ent.AddComponent<Kite::VFXComponent>();
            vfx.SetReference(Kite::UUID(7300000000006000003ULL), "vfx/VFX_ShellTrail.kiteasset");
            vfx.Active = false;
            vfx.Visible = false;
            SetEntityVisible(ent, false);
            m_Shells[i].Ent = ent;
        }
    }
    m_FxPoolReady = true;
}

void AbramsTankScript::ResetFxState() {
    m_MuzzleFlashTimer = 0.0f;
    m_CamShake = 0.0f;
    SetEntityVisible(m_MuzzleFlashEnt, false);
    for (auto& s : m_Shells) {
        s.Active = false;
        s.Life = 0.0f;
        SetEntityVisible(s.Ent, false);
    }
}

void AbramsTankScript::ResetRigControls() {
    const glm::quat kId(1.0f, 0.0f, 0.0f, 0.0f);
    SetRigControlTransform("cog_ctrl", glm::vec3(0.0f), kId);
    SetRigControlTransform("turret_ctrl", glm::vec3(0.0f), kId);
    SetRigControlTransform("gun_ctrl", glm::vec3(0.0f), kId);
    SetRigControlTransform("gun_recoil_ctrl", glm::vec3(0.0f), kId);
    SetRigControlTransform("mg_ctrl", glm::vec3(0.0f), kId);
    for (size_t i = 0; i < 7; ++i) {
        SetRigControlTransform(kLeftSuspCtrls[i], glm::vec3(0.0f), kId);
        SetRigControlTransform(kRightSuspCtrls[i], glm::vec3(0.0f), kId);
    }
    for (size_t i = 0; i < 9; ++i) {
        SetRigControlTransform(kLeftWheelCtrls[i], glm::vec3(0.0f), kId);
        SetRigControlTransform(kRightWheelCtrls[i], glm::vec3(0.0f), kId);
    }
}

void AbramsTankScript::UpdateSuspensionAndDrive(float dt, bool isDriven, bool blocked) {
    if (!HasComponent<Kite::TransformComponent>()) return;
    auto* sd = GetEntity().GetSceneData();
    auto* rt = sd ? sd->GetRuntimeScene() : nullptr;
    Kite::PhysicsScene* ps = rt ? rt->GetPhysicsScene() : nullptr;
    Kite::PhysicsBodyHandle body{};
    if (ps && HasComponent<Kite::RigidBody3D>()) {
        const auto h = GetComponent<Kite::RigidBody3D>().RuntimeBodyID;
        if (h.IsValid() && ps->IsBodyAlive(h)) body = h;
    }

    const auto& tc = GetComponent<Kite::TransformComponent>();
    const glm::vec3 tankPos = tc.Translation;
    const glm::quat tankRot = glm::normalize(tc.Rotation);
    const glm::vec3 worldFwd = tankRot * glm::vec3(1.0f, 0.0f, 0.0f);
    const glm::vec3 worldUp = tankRot * glm::vec3(0.0f, 1.0f, 0.0f);
    const glm::vec3 worldRight = tankRot * glm::vec3(0.0f, 0.0f, 1.0f);

    const float critDamp = 2.0f * std::sqrt(kSpringStiffness * kMassPerWheel);
    const float bumpDamp = critDamp * 0.72f;
    const float reboundDamp = critDamp * 0.90f;

    Kite::PhysicsQueryFilter filter{};
    const Kite::PhysicsBodyHandle ignoreBodies[1] = { body };
    if (body.IsValid()) filter.IgnoreBodies = ignoreBodies;

    int groundedCount = 0;
    auto processSide = [&](const std::array<glm::vec2, 7>& wheelsXZ,
                           const std::array<const char*, 7>& suspCtrls,
                           std::array<float, 7>& prevSuspM) {
        for (size_t i = 0; i < 7; ++i) {
            const glm::vec3 mountWorld = tankPos + tankRot * glm::vec3(wheelsXZ[i].x, kSuspMountY, wheelsXZ[i].y);
            Kite::RayCastHit hit{};
            float visualOffsetM = -0.10f;
            if (ps && ps->CastRay(mountWorld, -worldUp, kSuspMaxRayLen, hit, filter)) {
                ++groundedCount;
                const float hitDist = glm::length(hit.Position - mountWorld);
                const float compression = std::max(0.0f, kSuspRestLen - hitDist);
                const glm::vec3 ptVel = body.IsValid() ? ps->GetPointVelocity(body, mountWorld) : glm::vec3(0.0f);
                const float vertVel = glm::dot(ptVel, worldUp);
                const float damp = (vertVel < 0.0f) ? bumpDamp : reboundDamp;
                const float rawForce = kSpringStiffness * compression - damp * vertVel;
                const float clampedForce = std::clamp(rawForce, 0.0f, 2.6f * kWeightPerWheel);
                if (body.IsValid()) {
                    ps->AddForceAtPosition(body, worldUp * clampedForce, mountWorld);
                }
                visualOffsetM = std::clamp(kSuspMountY - hitDist, -0.14f, 0.30f);
            }
            const float smoothAlpha = 1.0f - std::exp(-24.0f * dt);
            prevSuspM[i] = glm::mix(prevSuspM[i], visualOffsetM, smoothAlpha);
            // Track suspension bones translate along bone-local +Z (cm).
            SetRigControlTransform(suspCtrls[i], glm::vec3(0.0f, 0.0f, prevSuspM[i] * 100.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
        }
    };

    processSide(kLeftRoadWheelsXZ, kLeftSuspCtrls, m_LeftSuspM);
    processSide(kRightRoadWheelsXZ, kRightSuspCtrls, m_RightSuspM);

    const glm::vec3 linVel = (ps && body.IsValid()) ? ps->GetLinearVelocity(body) : glm::vec3(0.0f);
    const glm::vec3 angVel = (ps && body.IsValid()) ? ps->GetAngularVelocity(body) : glm::vec3(0.0f);
    const float vFwd = glm::dot(linVel, worldFwd);
    const float vRight = glm::dot(linVel, worldRight);
    const float yawRate = glm::dot(angVel, worldUp);
    m_SpeedKmh = std::abs(vFwd) * 3.6f;

    // Gentle upright recovery torque only when badly tilted.
    if (ps && body.IsValid() && worldUp.y < 0.85f) {
        const glm::vec3 corrAxis = glm::cross(worldUp, glm::vec3(0.0f, 1.0f, 0.0f));
        ps->AddTorque(body, corrAxis * (kTankMassKg * 35.0f));
    }

    float throttle = 0.0f;
    float steer = 0.0f;
    bool brake = false;
    if (isDriven && !blocked) {
        if (Kite::Input::IsKeyPressed(Kite::KeyCode::W)) throttle += 1.0f;
        if (Kite::Input::IsKeyPressed(Kite::KeyCode::S)) throttle -= 1.0f;
        if (Kite::Input::IsKeyPressed(Kite::KeyCode::A)) steer += 1.0f; // CCW (left) around +Y up
        if (Kite::Input::IsKeyPressed(Kite::KeyCode::D)) steer -= 1.0f; // CW (right) around +Y up
        brake = Kite::Input::IsKeyPressed(Kite::KeyCode::Space) && (std::abs(vFwd) > 0.5f && throttle == 0.0f);
    }

    if (ps && body.IsValid() && groundedCount > 0) {
        const float gripScale = std::clamp(static_cast<float>(groundedCount) / 8.0f, 0.25f, 1.0f);

        // Longitudinal propulsion
        if (throttle > 0.0f && vFwd < MaxForwardSpeed) {
            const float taper = std::clamp(1.0f - (vFwd / std::max(1.0f, MaxForwardSpeed)) * 0.65f, 0.2f, 1.0f);
            ps->AddForce(body, worldFwd * (EngineForceN * throttle * taper * gripScale));
        } else if (throttle < 0.0f && vFwd > -MaxReverseSpeed) {
            const float taper = std::clamp(1.0f - (-vFwd / std::max(1.0f, MaxReverseSpeed)) * 0.65f, 0.2f, 1.0f);
            ps->AddForce(body, worldFwd * (EngineForceN * 0.72f * throttle * taper * gripScale));
        } else if (brake) {
            ps->AddForce(body, -worldFwd * (std::clamp(vFwd, -1.0f, 1.0f) * kTankMassKg * 9.0f * gripScale));
        } else {
            // Rolling drag when coasting
            ps->AddForce(body, -worldFwd * (vFwd * kTankMassKg * 1.1f * gripScale));
        }

        // Lateral grouser friction (kills sideways drifting)
        ps->AddForce(body, -worldRight * (vRight * kTankMassKg * 7.5f * gripScale));

        // Cross-drive differential steering & in-place neutral pivot turn
        if (std::abs(steer) > 0.01f) {
            const float pivotFactor = (std::abs(vFwd) < 2.0f) ? 1.15f : 0.90f;
            const float targetYawRate = steer * 0.95f * pivotFactor;
            const float yawErr = targetYawRate - yawRate;
            ps->AddTorque(body, worldUp * std::clamp(yawErr * TurnTorqueNm * 1.6f, -TurnTorqueNm, TurnTorqueNm) * gripScale);
        } else {
            ps->AddTorque(body, -worldUp * (yawRate * TurnTorqueNm * 0.85f * gripScale));
        }
    }

    // Spin all 18 wheels matching left/right track linear velocity (positive Y-axis spin rolls +X forward).
    const float vLeft = vFwd - yawRate * kTrackHalfWidthM;
    const float vRightTrack = vFwd + yawRate * kTrackHalfWidthM;
    m_LeftWheelAngleRad = WrapAngleRad(m_LeftWheelAngleRad + (vLeft / kRoadWheelRadiusM) * dt);
    m_RightWheelAngleRad = WrapAngleRad(m_RightWheelAngleRad + (vRightTrack / kRoadWheelRadiusM) * dt);

    const glm::quat qLeft = glm::angleAxis(m_LeftWheelAngleRad, glm::vec3(0.0f, 1.0f, 0.0f));
    const glm::quat qRight = glm::angleAxis(m_RightWheelAngleRad, glm::vec3(0.0f, 1.0f, 0.0f));
    for (size_t i = 0; i < 9; ++i) {
        SetRigControlTransform(kLeftWheelCtrls[i], glm::vec3(0.0f), qLeft);
        SetRigControlTransform(kRightWheelCtrls[i], glm::vec3(0.0f), qRight);
    }
}

void AbramsTankScript::UpdateTurretAndAim(float dt, bool isDriven, bool blocked, bool cursorLocked) {
    if (!HasComponent<Kite::TransformComponent>()) return;
    const auto& tc = GetComponent<Kite::TransformComponent>();
    const glm::vec3 tankPos = tc.Translation;
    const glm::quat tankRot = glm::normalize(tc.Rotation);
    const glm::quat invTankRot = glm::inverse(tankRot);

    if (isDriven && !blocked) {
        const bool vDown = Kite::Input::IsKeyPressed(Kite::KeyCode::V);
        const bool rmbDown = cursorLocked && Kite::Input::IsMouseButtonPressed(Kite::MouseCode::ButtonRight);
        if (vDown && !m_PrevV) {
            m_GunnerZoom = !m_GunnerZoom;
        }
        m_PrevV = vDown;
        if (cursorLocked && rmbDown) {
            m_GunnerZoom = true;
        }

        const float zoomSens = m_GunnerZoom ? 0.35f : 1.0f;
        const auto rawDelta = cursorLocked ? Kite::Input::GetMouseDelta() : std::pair<Kite::f32, Kite::f32>{ 0.0f, 0.0f };
        const glm::vec2 mouseDelta(rawDelta.first, rawDelta.second);
        if (std::abs(mouseDelta.x) > 1e-4f || std::abs(mouseDelta.y) > 1e-4f) {
            m_CamYawRad = WrapAngleRad(m_CamYawRad - mouseDelta.x * MouseSensitivity * zoomSens);
            m_CamPitchRad = std::clamp(m_CamPitchRad - mouseDelta.y * MouseSensitivity * zoomSens, -0.75f, 0.45f);
        }
        const float arrowSpeed = 1.6f * zoomSens;
        if (Kite::Input::IsKeyPressed(Kite::KeyCode::Left))  m_CamYawRad = WrapAngleRad(m_CamYawRad + arrowSpeed * dt);
        if (Kite::Input::IsKeyPressed(Kite::KeyCode::Right)) m_CamYawRad = WrapAngleRad(m_CamYawRad - arrowSpeed * dt);
        if (Kite::Input::IsKeyPressed(Kite::KeyCode::Up))    m_CamPitchRad = std::clamp(m_CamPitchRad + arrowSpeed * 0.7f * dt, -0.75f, 0.45f);
        if (Kite::Input::IsKeyPressed(Kite::KeyCode::Down))  m_CamPitchRad = std::clamp(m_CamPitchRad - arrowSpeed * 0.7f * dt, -0.75f, 0.45f);

        const float scroll = Kite::Input::GetMouseScrollY();
        if (std::abs(scroll) > 0.01f && !m_GunnerZoom) {
            m_CamDist = std::clamp(m_CamDist - scroll * 1.15f, 7.0f, 26.0f);
        }
    }

    const glm::vec3 camFwd = DirFromYawPitch(m_CamYawRad, m_CamPitchRad);
    const glm::vec3 turretWorldPos = tankPos + tankRot * kTurretLocalPos;
    const glm::vec3 camOrigin = turretWorldPos + glm::vec3(0.0f, 1.6f, 0.0f) - camFwd * (m_GunnerZoom ? 1.5f : m_CamDist);

    auto* sd = GetEntity().GetSceneData();
    auto* rt = sd ? sd->GetRuntimeScene() : nullptr;
    Kite::PhysicsScene* ps = rt ? rt->GetPhysicsScene() : nullptr;
    Kite::PhysicsBodyHandle body{};
    if (ps && HasComponent<Kite::RigidBody3D>()) {
        const auto h = GetComponent<Kite::RigidBody3D>().RuntimeBodyID;
        if (h.IsValid() && ps->IsBodyAlive(h)) body = h;
    }
    Kite::PhysicsQueryFilter filter{};
    const Kite::PhysicsBodyHandle ignoreBodies[1] = { body };
    if (body.IsValid()) filter.IgnoreBodies = ignoreBodies;

    Kite::RayCastHit aimHit{};
    if (isDriven && ps && ps->CastRay(camOrigin, camFwd, 240.0f, aimHit, filter)) {
        m_DesiredAimWorldPos = aimHit.Position;
    } else if (isDriven) {
        m_DesiredAimWorldPos = camOrigin + camFwd * 160.0f;
    }

    // 2-axis stabilized turret: track world aim direction in hull-local space (+X forward, +Z right, +Y up).
    const glm::vec3 desiredDirWorld = glm::normalize(m_DesiredAimWorldPos - turretWorldPos);
    const glm::vec3 desiredDirLocal = glm::normalize(invTankRot * desiredDirWorld);
    const float targetLocalYaw = std::atan2(-desiredDirLocal.z, desiredDirLocal.x);
    const float targetLocalPitch = std::clamp(
        std::asin(std::clamp(desiredDirLocal.y, -1.0f, 1.0f)),
        glm::radians(-10.0f),
        glm::radians(20.0f));

    const float yawDelta = WrapAngleRad(targetLocalYaw - m_TurretYawLocalRad);
    if (std::abs(yawDelta) > 0.0006f) {
        m_TurretYawLocalRad = MoveTowardsAngleRad(m_TurretYawLocalRad, targetLocalYaw, glm::radians(TurretTraverseDegPerSec) * dt);
    }
    const float pitchDelta = targetLocalPitch - m_GunPitchLocalRad;
    if (std::abs(pitchDelta) > 0.0006f) {
        m_GunPitchLocalRad = std::clamp(
            m_GunPitchLocalRad + std::clamp(pitchDelta,
                                            -glm::radians(GunElevationDegPerSec) * dt,
                                            glm::radians(GunElevationDegPerSec) * dt),
            glm::radians(-10.0f),
            glm::radians(20.0f));
    }

    const glm::quat turretLocalQ = glm::angleAxis(m_TurretYawLocalRad, glm::vec3(0.0f, 0.0f, 1.0f)); // bone +Z up
    const glm::quat gunLocalQ = glm::angleAxis(-m_GunPitchLocalRad, glm::vec3(0.0f, 1.0f, 0.0f)); // bone +Y left -> -pitch raises +X toward +Z
    SetRigControlTransform("turret_ctrl", glm::vec3(0.0f), turretLocalQ);
    SetRigControlTransform("gun_ctrl", glm::vec3(0.0f), gunLocalQ);

    // Barrel recoil slide along bone-local -X (cm).
    if (m_RecoilOffsetCm > 0.05f) {
        SetRigControlTransform("gun_recoil_ctrl", glm::vec3(-m_RecoilOffsetCm, 0.0f, 0.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
        m_RecoilOffsetCm *= std::exp(-7.5f * dt);
        if (m_RecoilOffsetCm <= 0.05f) {
            m_RecoilOffsetCm = 0.0f;
            SetRigControlTransform("gun_recoil_ctrl", glm::vec3(0.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
        }
    }

    // Compute exact world muzzle & barrel direction (matching model-space +X forward, +Y up, +Z right).
    const glm::quat turretModelQ = glm::angleAxis(m_TurretYawLocalRad, glm::vec3(0.0f, 1.0f, 0.0f));
    const glm::quat gunModelQ = turretModelQ * glm::angleAxis(m_GunPitchLocalRad, glm::vec3(0.0f, 0.0f, 1.0f));
    const glm::vec3 gunPivotWorld = turretWorldPos + tankRot * (turretModelQ * kGunPivotFromTurret);
    m_CurrentBarrelDirWorld = glm::normalize(tankRot * (gunModelQ * glm::vec3(1.0f, 0.0f, 0.0f)));
    m_CurrentMuzzleWorld = gunPivotWorld + m_CurrentBarrelDirWorld * kBarrelTipFromGunPivotM;

    Kite::RayCastHit muzzleHit{};
    if (ps && ps->CastRay(m_CurrentMuzzleWorld, m_CurrentBarrelDirWorld, 220.0f, muzzleHit, filter)) {
        m_ActualAimWorldPos = muzzleHit.Position;
    } else {
        m_ActualAimWorldPos = m_CurrentMuzzleWorld + m_CurrentBarrelDirWorld * 200.0f;
    }
}

void AbramsTankScript::FireCannon(const glm::vec3& muzzleWorld, const glm::vec3& barrelDirWorld) {
    m_RecoilOffsetCm = std::max(0.0f, RecoilKickCm);
    m_CamShake = 1.0f;
    m_ReloadCooldown = std::max(0.3f, ReloadTime);
    m_WasReloading = true;
    m_MuzzleFlashTimer = 0.14f;
    PlaySoundCue("audio/cues/SC_Cannon_Fire.kiteasset", muzzleWorld, 1.1f, 0.94f);

    // Physical 120mm cannon recoil impulse rocks the 60-ton hull backward on its torsion bars.
    if (auto* sd = GetEntity().GetSceneData()) {
        if (auto* rt = sd->GetRuntimeScene()) {
            if (auto* ps = rt->GetPhysicsScene(); ps && HasComponent<Kite::RigidBody3D>()) {
                const auto body = GetComponent<Kite::RigidBody3D>().RuntimeBodyID;
                if (body.IsValid() && ps->IsBodyAlive(body)) {
                    ps->AddImpulseAtPosition(body, -glm::normalize(barrelDirWorld) * 48000.0f, muzzleWorld);
                }
            }
        }
    }

    if (m_MuzzleFlashEnt && m_MuzzleFlashEnt.HasComponent<Kite::TransformComponent>()) {
        auto& mfTc = m_MuzzleFlashEnt.GetComponent<Kite::TransformComponent>();
        mfTc.Translation = muzzleWorld + barrelDirWorld * 0.45f;
        SetEntityVisible(m_MuzzleFlashEnt, true);
    }

    if (auto* sd = GetEntity().GetSceneData()) {
        if (auto* rt = sd->GetRuntimeScene()) {
            rt->GetVFXSystem().SpawnTransientEffectByAsset(
                Kite::UUID(7300000000006000001ULL),
                "vfx/VFX_CannonMuzzleBlast.kiteasset",
                muzzleWorld,
                QuatFromUpY(barrelDirWorld),
                glm::vec3(1.15f),
                10,
                ++m_VfxSeedCounter,
                rt->GetPhysicsScene());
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
                        const auto h = vfxSys.EnsureInstance(*sd, static_cast<entt::entity>(s.Ent), rt->GetPhysicsScene());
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

void AbramsTankScript::SpawnExplosion(const glm::vec3& pos, const glm::vec3& hitNormal, float scaleMul) {
    const float nLen = glm::length(hitNormal);
    const glm::vec3 n = (std::isfinite(nLen) && nLen > 1e-4f) ? (hitNormal / nLen) : glm::vec3(0.0f, 1.0f, 0.0f);
    PlaySoundCue("audio/cues/SC_Cannon_Explosion.kiteasset", pos, std::clamp(scaleMul, 0.8f, 1.3f), 1.0f);
    (void)ApplyDestructibleRadialDamage(pos, 1.85f * scaleMul, 130.0f * scaleMul, 16.0f * scaleMul, 1.7f);

    if (auto* sd = GetEntity().GetSceneData()) {
        if (auto* rt = sd->GetRuntimeScene()) {
            auto& vfxSys = rt->GetVFXSystem();
            auto* phys = rt->GetPhysicsScene();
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
}

void AbramsTankScript::UpdateBallisticsAndFx(float dt) {
    m_CamShake = std::max(0.0f, m_CamShake - dt * 3.5f);
    if (m_MuzzleFlashTimer > 0.0f) {
        m_MuzzleFlashTimer -= dt;
        if (m_MuzzleFlashTimer <= 0.0f) {
            SetEntityVisible(m_MuzzleFlashEnt, false);
        } else if (m_MuzzleFlashEnt && m_MuzzleFlashEnt.HasComponent<Kite::PointLightComponent>()) {
            m_MuzzleFlashEnt.GetComponent<Kite::PointLightComponent>().Intensity = 14.0f * (m_MuzzleFlashTimer / 0.14f);
        }
    }

    auto* sd = GetEntity().GetSceneData();
    auto* rt = sd ? sd->GetRuntimeScene() : nullptr;
    Kite::PhysicsScene* ps = rt ? rt->GetPhysicsScene() : nullptr;
    Kite::PhysicsBodyHandle body{};
    if (ps && HasComponent<Kite::RigidBody3D>()) {
        const auto h = GetComponent<Kite::RigidBody3D>().RuntimeBodyID;
        if (h.IsValid() && ps->IsBodyAlive(h)) body = h;
    }
    Kite::PhysicsQueryFilter filter{};
    const Kite::PhysicsBodyHandle ignoreBodies[1] = { body };
    if (body.IsValid()) filter.IgnoreBodies = ignoreBodies;

    for (auto& s : m_Shells) {
        if (!s.Active) continue;
        s.Life -= dt;
        if (s.Life <= 0.0f) {
            s.Active = false;
            SetEntityVisible(s.Ent, false);
            continue;
        }
        s.Vel.y -= ShellGravity * dt;
        const glm::vec3 step = s.Vel * dt;
        const float stepLen = glm::length(step);
        Kite::RayCastHit hit{};
        if (ps && stepLen > 1e-4f && ps->CastRay(s.Pos, step / stepLen, stepLen, hit, filter)) {
            SpawnExplosion(hit.Position, hit.Normal, 1.25f);
            s.Active = false;
            SetEntityVisible(s.Ent, false);
            continue;
        }
        s.Pos += step;
        if (s.Pos.y < -1.0f) {
            s.Active = false;
            SetEntityVisible(s.Ent, false);
            continue;
        }
        if (s.Ent && s.Ent.HasComponent<Kite::TransformComponent>()) {
            auto& sTc = s.Ent.GetComponent<Kite::TransformComponent>();
            sTc.Translation = s.Pos;
            sTc.Rotation = glm::quatLookAt(-glm::normalize(s.Vel), glm::vec3(0.0f, 1.0f, 0.0f));
        }
    }
}

void AbramsTankScript::UpdateReticleHUD(const glm::vec3& camPos, const glm::vec3& camFwd, float fovDeg) {
    Kite::Entity hudEnt = FindEntityByTag("MechHUD");
    std::shared_ptr<Kite::UIInstance> uiInst;
    if (hudEnt && hudEnt.HasComponent<Kite::UICanvasComponent>()) {
        auto& canvas = hudEnt.GetComponent<Kite::UICanvasComponent>();
        canvas.DataSourceEntityID = GetEntity().GetUUID();
        uiInst = canvas.Instance;
    }

    SetUI("hudVisible", true);
    SetUI("gunnerZoom", m_GunnerZoom);
    SetUI("targetLocked", false);

    const bool reloading = (m_ReloadCooldown > 0.001f);
    SetUI("gunReloading", reloading);
    const float reloadProg = (ReloadTime > 1e-4f)
        ? std::clamp(1.0f - (m_ReloadCooldown / ReloadTime), 0.0f, 1.0f)
        : 1.0f;
    SetUI("reloadProgress", reloadProg);

    const float distM = glm::length(m_ActualAimWorldPos - m_CurrentMuzzleWorld);
    char buf[96]{};
    if (distM >= 199.5f) {
        std::snprintf(buf, sizeof(buf), "M1A1 | %.0f km/h | >200 m", m_SpeedKmh);
    } else {
        std::snprintf(buf, sizeof(buf), "M1A1 | %.0f km/h | %.0f m", m_SpeedKmh, distM);
    }
    SetUI("rangeText", std::string(buf));

    if (reloading) {
        std::snprintf(buf, sizeof(buf), "RELOAD %.1fs | [TAB] Mech", m_ReloadCooldown);
        SetUI("reloadText", std::string(buf));
    } else {
        SetUI("reloadText", std::string("120mm HE READY | [TAB] Mech"));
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

void AbramsTankScript::OnFixedUpdate(Kite::Timestep ts) {
    VehicleControlHub::TickSwitchOnce(++m_TickCounter);
    const float dt = std::clamp(ts.GetSeconds(), 0.0f, 0.05f);
    const bool isDriven = VehicleControlHub::IsActive(ActiveVehicleRole::Abrams);
    const bool blocked = Kite::Input::IsGameplayInputBlocked();
    const bool cursorLocked = (Kite::Input::GetCursorMode() == Kite::CursorMode::Locked);

    if (m_ReloadCooldown > 0.0f) {
        m_ReloadCooldown = std::max(0.0f, m_ReloadCooldown - dt);
        if (m_WasReloading && m_ReloadCooldown <= 0.0f) {
            m_WasReloading = false;
            if (isDriven) {
                PlaySoundCue("audio/cues/SC_Mech_PowerUp.kiteasset", m_CurrentMuzzleWorld, 0.35f, 1.3f);
            }
        }
    }

    if (isDriven && !blocked) {
        const bool rDown = Kite::Input::IsKeyPressed(Kite::KeyCode::R);
        if (rDown && !m_PrevR) {
            if (HasComponent<Kite::TransformComponent>()) {
                auto& tc = GetComponent<Kite::TransformComponent>();
                tc.Translation = m_SpawnPos;
                tc.Rotation = m_SpawnRot;
                if (auto* sd = GetEntity().GetSceneData()) {
                    if (auto* rt = sd->GetRuntimeScene()) {
                        if (auto* ps = rt->GetPhysicsScene(); ps && HasComponent<Kite::RigidBody3D>()) {
                            const auto body = GetComponent<Kite::RigidBody3D>().RuntimeBodyID;
                            if (body.IsValid() && ps->IsBodyAlive(body)) {
                                ps->SetLinearVelocity(body, glm::vec3(0.0f));
                                ps->SetAngularVelocity(body, glm::vec3(0.0f));
                            }
                        }
                    }
                }
                NotifyTransformDiscontinuity();
            }
            m_TurretYawLocalRad = 0.0f;
            m_GunPitchLocalRad = 0.04f;
            m_LeftWheelAngleRad = 0.0f;
            m_RightWheelAngleRad = 0.0f;
            m_LeftSuspM.fill(0.0f);
            m_RightSuspM.fill(0.0f);
            m_RecoilOffsetCm = 0.0f;
            m_ReloadCooldown = 0.0f;
            m_CamInitialized = false;
            ResetRigControls();
            ResetFxState();
        }
        m_PrevR = rDown;
    }

    UpdateSuspensionAndDrive(dt, isDriven, blocked);
    UpdateTurretAndAim(dt, isDriven, blocked, cursorLocked);

    if (isDriven && !blocked) {
        const bool fireDown = (cursorLocked && Kite::Input::IsMouseButtonPressed(Kite::MouseCode::ButtonLeft));
        if (fireDown && !m_PrevLMB && m_ReloadCooldown <= 0.0f) {
            FireCannon(m_CurrentMuzzleWorld, m_CurrentBarrelDirWorld);
        }
        m_PrevLMB = fireDown;
    } else {
        m_PrevLMB = false;
    }

    UpdateBallisticsAndFx(dt);
}

void AbramsTankScript::OnLateUpdate(Kite::Timestep ts) {
    if (!FollowCamera || !VehicleControlHub::IsActive(ActiveVehicleRole::Abrams) || !HasComponent<Kite::TransformComponent>()) {
        return;
    }
    const float dt = std::clamp(ts.GetSeconds(), 0.0f, 0.05f);
    const float angAlpha = (dt > 1e-6f) ? (1.0f - std::exp(-30.0f * dt)) : 1.0f;
    const float distAlpha = (dt > 1e-6f) ? (1.0f - std::exp(-16.0f * dt)) : 1.0f;

    m_RenderCamYawRad = WrapAngleRad(m_RenderCamYawRad + WrapAngleRad(m_CamYawRad - m_RenderCamYawRad) * angAlpha);
    m_RenderCamPitchRad = glm::mix(m_RenderCamPitchRad, m_CamPitchRad, angAlpha);
    m_RenderCamDist = glm::mix(m_RenderCamDist, m_CamDist, distAlpha);
    m_RenderZoomBlend = glm::mix(m_RenderZoomBlend, m_GunnerZoom ? 1.0f : 0.0f, distAlpha);

    const auto& tc = GetComponent<Kite::TransformComponent>();
    const glm::vec3 tankPos = tc.Translation;
    const glm::quat tankRot = glm::normalize(tc.Rotation);
    const glm::vec3 renderFwd = DirFromYawPitch(m_RenderCamYawRad, m_RenderCamPitchRad);
    const glm::vec3 orbitPivot = tankPos + glm::vec3(0.0f, 2.8f, 0.0f);
    const glm::vec3 gunnerPivot = tankPos + tankRot * kTurretLocalPos + glm::vec3(0.0f, 0.95f, 0.0f) + m_CurrentBarrelDirWorld * 2.0f;
    const glm::vec3 rawPivot = glm::mix(orbitPivot, gunnerPivot, m_RenderZoomBlend);

    if (!m_CamInitialized || dt <= 1e-6f) {
        m_SmoothedPivot = rawPivot;
        m_CamInitialized = true;
    } else {
        m_SmoothedPivot = glm::mix(m_SmoothedPivot, rawPivot, 1.0f - std::exp(-16.0f * dt));
    }

    float boomDist = glm::mix(m_RenderCamDist, 1.6f, m_RenderZoomBlend);
    if (renderFwd.y > 0.02f) {
        const float minCamY = tankPos.y + 1.2f;
        const float candidateY = m_SmoothedPivot.y - renderFwd.y * boomDist;
        if (candidateY < minCamY) {
            boomDist = std::clamp((m_SmoothedPivot.y - minCamY) / renderFwd.y, 2.5f, boomDist);
        }
    }

    glm::vec3 camPos = m_SmoothedPivot - renderFwd * boomDist;
    camPos.y += m_CamShake * 0.14f;

    Kite::Entity camEnt = FindEntityByTag("MainCamera");
    const float currentFov = glm::mix(50.0f, 20.0f, m_RenderZoomBlend);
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

KITE_REGISTER_SCRIPT(AbramsTankScript)
