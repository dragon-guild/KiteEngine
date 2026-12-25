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

#include <Kite/AnimationMontage.hpp>
#include <Kite/AnimationResources.hpp>
#include <Kite/ChooserTable.hpp>
#include <Kite/CompiledControllerProgram.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/LocomotionWarping.hpp>
#include <Kite/PoseHistory.hpp>
#include <Kite/PoseSearchDatabase.hpp>
#include <Kite/PoseSearchSchema.hpp>

#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <filesystem>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

using namespace Kite;

namespace {

    int g_Failures = 0;

    void Check(bool cond, const char* expr, int line) {
        if (!cond) {
            std::fprintf(stderr, "[FAIL] line %d: %s\n", line, expr);
            ++g_Failures;
        }
    }

#define CHECK(expr) Check((expr), #expr, __LINE__)

    glm::vec2 NormalizeXZ(const glm::vec2& v, const glm::vec2& fallback = glm::vec2(0.0f, 1.0f)) {
        const float lenSq = glm::dot(v, v);
        if (lenSq < 1e-8f) return fallback;
        return v / std::sqrt(lenSq);
    }

    glm::vec2 RotateXZIntoCharFrame(const glm::vec2& worldVecXZ, const glm::vec2& frameFwdXZ) {
        const glm::vec2 right(frameFwdXZ.y, -frameFwdXZ.x);
        return glm::vec2(glm::dot(worldVecXZ, right), glm::dot(worldVecXZ, frameFwdXZ));
    }

    void FillFutureTrajectory(PoseSearchQuery& q,
                              const glm::vec2& curVelXZ,
                              const glm::vec2& desiredVelXZ,
                              const glm::vec2& curFwdXZ,
                              const glm::vec2& desiredFwdXZ) {
        constexpr std::array<float, 3> kFuture = { 0.2f, 0.4f, 0.8f };
        constexpr std::array<float, 3> kLegacy = { 0.3f, 0.6f, 1.0f };
        auto sim = [&](const std::array<float, 3>& horizons, auto& outPos, auto& outFac) {
            glm::vec2 pos(0.0f);
            glm::vec2 vel = curVelXZ;
            glm::vec2 fwd = curFwdXZ;
            float t = 0.0f;
            for (size_t i = 0; i < 3; ++i) {
                while (t + 1e-4f < horizons[i]) {
                    const float step = std::min(0.05f, horizons[i] - t);
                    const glm::vec2 diff = desiredVelXZ - vel;
                    const float dLen = glm::length(diff);
                    const float maxDelta = 9.0f * step;
                    vel = (dLen <= maxDelta || dLen < 1e-5f) ? desiredVelXZ : (vel + (diff / dLen) * maxDelta);
                    pos += vel * step;
                    fwd = NormalizeXZ(glm::mix(fwd, desiredFwdXZ, 1.0f - std::exp(-7.5f * step)), fwd);
                    t += step;
                }
                outPos[i] = RotateXZIntoCharFrame(pos, curFwdXZ);
                outFac[i] = NormalizeXZ(RotateXZIntoCharFrame(fwd, curFwdXZ));
            }
        };

        std::array<glm::vec2, 3> fPos{}, fFac{};
        sim(kFuture, fPos, fFac);
        q.FutureTrajectoryCount = 3u;
        for (size_t i = 0; i < 3; ++i) {
            q.FutureTrajectoryOffsets[i] = kFuture[i];
            q.FutureTrajectoryPosXZ[i] = fPos[i];
            q.FutureTrajectoryFacingXZ[i] = fFac[i];
        }
        sim(kLegacy, q.TrajectoryPosXZ, q.TrajectoryFacingXZ);
    }

    bool TestGASP12sSmoothnessProbe() {
        const std::filesystem::path contentRoot = std::filesystem::path("Samples/GASPAniGym/Content");
        if (!std::filesystem::exists(contentRoot)) {
            std::fprintf(stderr, "[FAIL] Missing %s\n", contentRoot.string().c_str());
            return false;
        }
        FileSystem::SetAssetDirectory(contentRoot);

        std::string diag;
        auto rig = LoadAnimationSkeleton("characters/UEFN_Mannequin/UEFN_Mannequin_Skeleton.kiteasset", "", &diag);
        CHECK(rig != nullptr && rig->IsValid());
        if (!rig) {
            std::fprintf(stderr, "[FAIL] LoadAnimationSkeleton: %s\n", diag.c_str());
            return false;
        }

        auto prog = LoadCompiledControllerProgram(
            "characters/UEFN_Mannequin/GASP_Mannequin_Controller.kiteasset", rig, "", &diag);
        CHECK(prog != nullptr);
        if (!prog) {
            std::fprintf(stderr, "[FAIL] LoadCompiledControllerProgram: %s\n", diag.c_str());
            return false;
        }

        AnimatorInstanceState inst;
        inst.Initialize(prog);
        inst.ConfigureMotionMatchBlendStack(6u, BlendStackCurveMode::Quintic);
        inst.SetMotionMatchInterruptMode(MotionMatchInterruptMode::InterruptOnDatabaseChange);

        const int32_t pelvisIdx = rig->FindBoneIndex("pelvis");
        const int32_t lfIdx = rig->FindBoneIndex("foot_l");
        const int32_t rfIdx = rig->FindBoneIndex("foot_r");
        CHECK(pelvisIdx >= 0 && lfIdx >= 0 && rfIdx >= 0);

        const int32_t footLockLIdx = prog->FindCurveIndex("FootLock_L");
        const int32_t footLockRIdx = prog->FindCurveIndex("FootLock_R");
        CHECK(footLockLIdx >= 0 && footLockRIdx >= 0);
        float maxFootLockL = 0.0f;
        float maxFootLockR = 0.0f;

        constexpr float dt = 1.0f / 60.0f;
        constexpr int totalTicks = 720; // 12.0s @ 60Hz

        glm::vec3 worldPos(0.0f);
        glm::vec2 worldFwd(0.0f, -1.0f);
        glm::vec2 worldVel(0.0f);

        bool hasPrevPose = false;
        glm::vec3 prevPelvis(0.0f), prevLF(0.0f), prevRF(0.0f);
        float maxPelvisDelta = 0.0f;
        float maxFootDelta = 0.0f;
        uint32_t nanCount = 0u;
        uint32_t maxActiveLayers = 0u;
        int steadyStateSpikes = 0;

        std::set<std::string> observedDbs;
        bool isPivoting = false;
        float pivotHoldTimer = 0.0f;
        bool isStarting = false;
        float startHoldTimer = 0.0f;
        bool prevWishActive = false;

        for (int tick = 0; tick < totalTicks; ++tick) {
            const float t = tick * dt;
            glm::vec2 desiredDir(0.0f, -1.0f);
            float desiredSpeed = 0.0f;
            bool crouch = false;
            int32_t gait = 0;
            bool steadyState = false;

            if (t < 0.6f) {
                desiredSpeed = 0.0f; gait = 0; steadyState = (t > 0.25f);
            } else if (t < 1.8f) {
                desiredDir = { 0.0f, -1.0f }; desiredSpeed = 4.6f; gait = 2; steadyState = (t > 1.3f); // Idle -> Run Start -> Run
            } else if (t < 3.0f) {
                desiredDir = { 0.0f, -1.0f }; desiredSpeed = 2.0f; gait = 1; steadyState = (t > 2.3f);
            } else if (t < 4.0f) {
                desiredDir = { 0.0f, -1.0f }; desiredSpeed = 4.6f; gait = 2; steadyState = (t > 3.3f);
            } else if (t < 5.5f) {
                desiredDir = { 1.0f, 0.0f }; desiredSpeed = 4.6f; gait = 2; steadyState = (t > 4.6f); // 90 deg turn
            } else if (t < 7.0f) {
                desiredDir = { -1.0f, 0.0f }; desiredSpeed = 4.6f; gait = 2; steadyState = (t > 6.1f); // 180 deg pivot
            } else if (t < 8.5f) {
                desiredDir = { -1.0f, 0.0f }; desiredSpeed = 6.5f; gait = 3; steadyState = (t > 7.6f); // sprint
            } else if (t < 10.0f) {
                desiredSpeed = 0.0f; gait = 0; steadyState = (t > 9.3f); // stop/idle
            } else if (t < 11.5f) {
                desiredDir = { 0.0f, 1.0f }; desiredSpeed = 1.6f; crouch = true; gait = 1; steadyState = (t > 10.6f);
            } else {
                desiredSpeed = 0.0f; crouch = false; gait = 0;
            }

            const glm::vec2 desiredVel = desiredDir * desiredSpeed;
            const glm::vec2 dv = desiredVel - worldVel;
            const float dvLen = glm::length(dv);
            const float maxStep = 9.0f * dt;
            worldVel = (dvLen <= maxStep || dvLen < 1e-5f) ? desiredVel : (worldVel + (dv / dvLen) * maxStep);
            worldPos += glm::vec3(worldVel.x, 0.0f, worldVel.y) * dt;
            const float curSpeed = glm::length(worldVel);
            const glm::vec2 velDir = (curSpeed > 0.25f) ? (worldVel / curSpeed) : worldFwd;
            const float velWishDot = (desiredSpeed > 0.1f && curSpeed > 0.25f) ? glm::dot(velDir, desiredDir) : 1.0f;

            pivotHoldTimer = std::max(0.0f, pivotHoldTimer - dt);
            if (!crouch && desiredSpeed > 0.1f && curSpeed > 1.35f && velWishDot < -0.35f) {
                isPivoting = true;
                pivotHoldTimer = 0.35f;
            } else if (isPivoting) {
                const bool launchedNewDir = (velWishDot > 0.70f && curSpeed > 2.2f && pivotHoldTimer <= 0.12f);
                if (crouch || desiredSpeed <= 0.1f || launchedNewDir || (pivotHoldTimer <= 0.0f && velWishDot > 0.0f)) {
                    isPivoting = false;
                    pivotHoldTimer = 0.0f;
                }
            }

            const bool wishActive = (desiredSpeed > 0.1f);
            if (!crouch && !isPivoting && gait == 2 && !prevWishActive && curSpeed < 1.2f) {
                isStarting = true;
                startHoldTimer = 0.55f;
            } else if (isStarting) {
                startHoldTimer = std::max(0.0f, startHoldTimer - dt);
                if (crouch || isPivoting || !wishActive || gait != 2 || startHoldTimer <= 0.0f || curSpeed > 3.2f) {
                    isStarting = false;
                    startHoldTimer = 0.0f;
                }
            }
            prevWishActive = wishActive;

            if (desiredSpeed > 0.1f) {
                const glm::vec2 targetFwd = (velWishDot < -0.20f && curSpeed > 1.15f) ? velDir : desiredDir;
                const float turnRate = (isPivoting && velWishDot >= -0.20f) ? 9.0f : 6.0f;
                worldFwd = NormalizeXZ(glm::mix(worldFwd, targetFwd, 1.0f - std::exp(-turnRate * dt)), worldFwd);
            }

            inst.SetActorWorldTransform(worldPos, worldFwd);
            inst.SetBool("IsGrounded", true);
            inst.SetBool("IsCrouching", crouch);
            inst.SetBool("StrafeMode", false);
            inst.SetBool("IsPivoting", isPivoting);
            inst.SetBool("IsStarting", isStarting);
            inst.SetFloat("VerticalVelocity", 0.0f);
            inst.SetFloat("Speed", curSpeed);
            inst.SetInt("Gait", gait);

            PoseSearchQuery query{};
            if (const auto& activeDb = inst.GetActivePoseSearchDatabase()) {
                observedDbs.insert(activeDb->GetName());
                inst.BuildMotionMatchQueryFromHistory(activeDb->GetSchema(), query);
            }
            FillFutureTrajectory(query, worldVel, desiredVel, worldFwd, desiredDir);
            inst.SetMotionMatchQuery(query);
            inst.StepFixed(dt);

            if (const auto& activeDb = inst.GetActivePoseSearchDatabase()) {
                observedDbs.insert(activeDb->GetName());
            }
            maxActiveLayers = std::max(maxActiveLayers, inst.GetMotionMatchBlendStack().GetActiveLayerCount());
            maxFootLockL = std::max(maxFootLockL, inst.GetCurveValue("FootLock_L", 0.0f));
            maxFootLockR = std::max(maxFootLockR, inst.GetCurveValue("FootLock_R", 0.0f));

            const auto& globals = inst.GetGlobalMatrices();
            if (pelvisIdx >= 0 && lfIdx >= 0 && rfIdx >= 0 &&
                static_cast<size_t>(std::max({ pelvisIdx, lfIdx, rfIdx })) < globals.size()) {
                const glm::vec3 pPos = glm::vec3(globals[static_cast<size_t>(pelvisIdx)][3]);
                const glm::vec3 lfPos = glm::vec3(globals[static_cast<size_t>(lfIdx)][3]);
                const glm::vec3 rfPos = glm::vec3(globals[static_cast<size_t>(rfIdx)][3]);

                if (!std::isfinite(pPos.x) || !std::isfinite(pPos.y) || !std::isfinite(pPos.z) ||
                    !std::isfinite(lfPos.x) || !std::isfinite(lfPos.y) || !std::isfinite(lfPos.z) ||
                    !std::isfinite(rfPos.x) || !std::isfinite(rfPos.y) || !std::isfinite(rfPos.z)) {
                    ++nanCount;
                } else if (hasPrevPose) {
                    const float pDelta = glm::length(pPos - prevPelvis);
                    const float fDelta = std::max(glm::length(lfPos - prevLF), glm::length(rfPos - prevRF));
                    maxPelvisDelta = std::max(maxPelvisDelta, pDelta);
                    maxFootDelta = std::max(maxFootDelta, fDelta);
                    if (steadyState && pDelta > 0.35f) {
                        ++steadyStateSpikes;
                    }
                }
                prevPelvis = pPos;
                prevLF = lfPos;
                prevRF = rfPos;
                hasPrevPose = true;
            }
        }

        const uint32_t orientJumpCount = inst.GetMotionMatchJumpCount();
        const uint32_t orientSearchCount = inst.GetMotionMatchSearchCount();
        std::printf("[INFO] GASP 12s Probe: observedDBs=%zu poseHistorySamples=%u maxLayers=%u jumps=%u searches=%u maxPelvisDelta=%.4fm maxFootDelta=%.4fm steadySpikes=%d nanCount=%u\n",
                    observedDbs.size(), inst.GetPoseHistory().GetSampleCount(), maxActiveLayers,
                    orientJumpCount, orientSearchCount,
                    maxPelvisDelta, maxFootDelta, steadyStateSpikes, nanCount);
        for (const auto& dbName : observedDbs) {
            std::printf("  - DB: %s\n", dbName.c_str());
        }

        // Exercise StrafeMode=true for 2s to verify Strafe DB selection cleanly.
        bool sawRunStrafe = false;
        for (int tick = 0; tick < 120; ++tick) {
            const glm::vec2 strafeDir(1.0f, 0.0f);
            const glm::vec2 desiredVel = strafeDir * 4.6f;
            worldVel = glm::mix(worldVel, desiredVel, 0.15f);
            worldPos += glm::vec3(worldVel.x, 0.0f, worldVel.y) * dt;
            inst.SetActorWorldTransform(worldPos, glm::vec2(0.0f, -1.0f));
            inst.SetBool("IsGrounded", true);
            inst.SetBool("IsCrouching", false);
            inst.SetBool("StrafeMode", true);
            inst.SetFloat("VerticalVelocity", 0.0f);
            inst.SetFloat("Speed", glm::length(worldVel));
            inst.SetInt("Gait", 2);
            PoseSearchQuery sq{};
            if (const auto& activeDb = inst.GetActivePoseSearchDatabase()) {
                inst.BuildMotionMatchQueryFromHistory(activeDb->GetSchema(), sq);
            }
            FillFutureTrajectory(sq, worldVel, desiredVel, glm::vec2(0.0f, -1.0f), glm::vec2(0.0f, -1.0f));
            inst.SetMotionMatchQuery(sq);
            inst.StepFixed(dt);
            if (const auto& activeDb = inst.GetActivePoseSearchDatabase();
                activeDb && activeDb->GetName() == "PSDB_GASP_Run_Strafe") {
                sawRunStrafe = true;
            }
        }
        CHECK(sawRunStrafe);

        // Verify LocomotionWarpingSolver (Orientation + Stride Warping + FootLocking) on UEFN_Mannequin Z-up cm rig.
        std::vector<size_t> evalOrder;
        CHECK(rig->BuildEvaluationOrder(evalOrder));
        AnimationPose warpPose = inst.GetCurrentPose();
        LocomotionWarpingConfig lwCfg{};
        lwCfg.Enabled = true;
        lwCfg.PelvisBoneName = "pelvis";
        lwCfg.SpineRootBoneName = "spine_01";
        lwCfg.ReferenceClipSpeed = 4.8f;
        lwCfg.MinStrideScale = 0.65f;
        lwCfg.MaxStrideScale = 1.35f;
        lwCfg.StrideWeight = 0.70f;
        lwCfg.OrientationWeight = 0.85f;
        lwCfg.MaxOrientationWarpRadians = 0.65f;
        lwCfg.SpineCounterRotationRatio = 0.70f;
        lwCfg.HipHeightCompensationScale = 0.12f;
        lwCfg.EnableFootLocking = true;
        lwCfg.LockCurveThreshold = 0.50f;
        lwCfg.LockReleaseBlendRate = 18.0f;
        lwCfg.MaxFootLockDistance = 0.45f;
        lwCfg.Feet = {
            { "LeftFoot", "thigh_l", "calf_l", "foot_l", "FootLock_L", glm::vec3(0, 0, 1), 0.995f, 1.0f },
            { "RightFoot", "thigh_r", "calf_r", "foot_r", "FootLock_R", glm::vec3(0, 0, 1), 0.995f, 1.0f }
        };
        LocomotionWarpingInput lwIn{};
        lwIn.ActorWorldPosD = glm::dvec3(0.0);
        lwIn.ActorWorldMatrix = glm::mat4(1.0f);
        lwIn.GroundVelocityWorld = glm::vec3(2.0f, 0.0f, 5.2f);
        lwIn.IsGrounded = true;
        lwIn.SampleCurveFn = [&](const std::string& n) { return inst.GetCurveValue(n, 0.0f); };
        LocomotionWarpingRuntimeState lwState{};
        std::string lwDiag;
        const bool lwOk = LocomotionWarpingSolver::Solve(
            warpPose, *rig, evalOrder, lwCfg, lwIn, dt, lwState, &lwDiag);
        bool warpFinite = lwOk;
        if (lwOk) {
            for (const auto& bt : warpPose.Transforms) {
                if (!std::isfinite(bt.Translation.x) || !std::isfinite(bt.Translation.y) || !std::isfinite(bt.Translation.z) ||
                    !std::isfinite(bt.Rotation.w) || !std::isfinite(bt.Rotation.x) || !std::isfinite(bt.Rotation.y) || !std::isfinite(bt.Rotation.z)) {
                    warpFinite = false;
                    break;
                }
            }
        }
        std::printf("[INFO] GASP Strafe & Warp: sawRunStrafe=%s footLockMax=(%.3f, %.3f) lwOk=%s lwFinite=%s stride=%.3f yaw=%.3frad diag='%s'\n",
                    sawRunStrafe ? "true" : "false", maxFootLockL, maxFootLockR,
                    lwOk ? "true" : "false", warpFinite ? "true" : "false",
                    lwState.SmoothedStrideScale, lwState.SmoothedOrientationYaw, lwDiag.c_str());
        CHECK(maxFootLockL > 0.5f && maxFootLockR > 0.5f);
        CHECK(warpFinite);

        CHECK(observedDbs.contains("PSDB_GASP_Idle"));
        CHECK(observedDbs.contains("PSDB_GASP_Walk"));
        CHECK(observedDbs.contains("PSDB_GASP_Run"));
        CHECK(observedDbs.contains("PSDB_GASP_Run_Pivot"));
        CHECK(observedDbs.contains("PSDB_GASP_Sprint"));
        CHECK(observedDbs.contains("PSDB_GASP_Crouch"));

        // Exercise Idle -> Run with IsStarting=true to verify PSDB_GASP_Run_Start selection.
        bool sawRunStart = false;
        inst.SetBool("IsCrouching", false);
        inst.SetBool("StrafeMode", false);
        inst.SetBool("IsPivoting", false);
        inst.SetBool("IsStarting", false);
        inst.SetFloat("Speed", 0.0f);
        inst.SetInt("Gait", 0);
        for (int i = 0; i < 10; ++i) {
            inst.StepFixed(dt);
        }
        inst.SetBool("IsStarting", true);
        inst.SetFloat("Speed", 0.5f);
        inst.SetInt("Gait", 2);
        PoseSearchQuery startQ{};
        if (const auto& activeDb = inst.GetActivePoseSearchDatabase()) {
            inst.BuildMotionMatchQueryFromHistory(activeDb->GetSchema(), startQ);
        }
        FillFutureTrajectory(startQ, { 0.0f, -0.5f }, { 0.0f, -4.6f }, { 0.0f, -1.0f }, { 0.0f, -1.0f });
        inst.SetMotionMatchQuery(startQ);
        for (int i = 0; i < 15; ++i) {
            inst.StepFixed(dt);
            if (const auto& activeDb = inst.GetActivePoseSearchDatabase();
                activeDb && activeDb->GetName() == "PSDB_GASP_Run_Start") {
                sawRunStart = true;
            }
        }
        std::printf("[INFO] GASP RunStart check: sawRunStart=%s\n", sawRunStart ? "true" : "false");
        CHECK(sawRunStart);
        CHECK(inst.GetPoseHistory().GetSampleCount() > 0u);
        CHECK(nanCount == 0u);
        CHECK(steadyStateSpikes == 0);
        CHECK(maxPelvisDelta < 0.50f);
        CHECK(maxFootDelta < 0.65f);

        return g_Failures == 0;
    }

    bool TestGASPTraversalChooserAndMontages() {
        const std::filesystem::path contentRoot("Samples/GASPAniGym/Content");
        FileSystem::SetAssetDirectory(contentRoot);

        std::string diag;
        auto rig = LoadAnimationSkeleton("characters/UEFN_Mannequin/UEFN_Mannequin_Skeleton.kiteasset", "", &diag);
        CHECK(rig != nullptr && rig->IsValid());
        if (!rig) return false;

        auto prog = LoadCompiledControllerProgram(
            "characters/UEFN_Mannequin/GASP_Mannequin_Controller.kiteasset", rig, "", &diag);
        CHECK(prog != nullptr);
        if (!prog) return false;

        auto chooser = LoadChooserTableResource("characters/UEFN_Mannequin/CHT_GASP_Traversal.kiteasset", "", &diag);
        CHECK(chooser != nullptr);
        if (!chooser) {
            std::fprintf(stderr, "[FAIL] LoadChooserTableResource(CHT_GASP_Traversal): %s\n", diag.c_str());
            return false;
        }

        struct TraversalCase {
            const char* Label;
            float Height;
            float Depth;
            float Speed;
            bool BackDrop;
            const char* ExpectedRef;
        };
        const TraversalCase kCases[] = {
            { "Hurdle_Low_065m_Run",  0.65f, 0.35f, 4.5f, true,  "characters/UEFN_Mannequin/montages/MTG_Traversal_Hurdle_Run.kiteasset" },
            { "Hurdle_Low_065m_Walk", 0.65f, 0.35f, 1.8f, true,  "characters/UEFN_Mannequin/montages/MTG_Traversal_Hurdle_Walk.kiteasset" },
            { "Vault_Wall_105m_Run",  1.05f, 0.45f, 4.5f, true,  "characters/UEFN_Mannequin/montages/MTG_Traversal_Vault_Run.kiteasset" },
            { "Vault_Wall_105m_Idle", 1.05f, 0.45f, 0.5f, true,  "characters/UEFN_Mannequin/montages/MTG_Traversal_Vault_Stand.kiteasset" },
            { "Mantle_Ledge_120m",    1.20f, 2.50f, 4.5f, false, "characters/UEFN_Mannequin/montages/MTG_Traversal_Mantle_Run.kiteasset" },
            { "Mantle_Ledge_180m",    1.80f, 3.00f, 0.5f, false, "characters/UEFN_Mannequin/montages/MTG_Traversal_Mantle_Stand.kiteasset" },
            { "Climb_Ledge_240m_Run", 2.40f, 3.50f, 4.5f, false, "characters/UEFN_Mannequin/montages/MTG_Traversal_Climb_Run.kiteasset" },
            { "Climb_Ledge_240m_St",  2.40f, 3.50f, 0.5f, false, "characters/UEFN_Mannequin/montages/MTG_Traversal_Climb_Stand.kiteasset" },
        };

        for (const auto& tc : kCases) {
            ChooserEvalContext ctx;
            ctx.SetFloat("ObstacleHeight", tc.Height);
            ctx.SetFloat("ObstacleDepth", tc.Depth);
            ctx.SetFloat("EntrySpeed", tc.Speed);
            ctx.SetBool("HasBackDrop", tc.BackDrop);
            ChooserEvalResult res{};
            CHECK(chooser->Evaluate(ctx, res));
            CHECK(res.Matched);
            CHECK(res.ResultKind == ChooserResultKind::AnimationMontage);
            CHECK(res.ResultAssetRef == tc.ExpectedRef);

            auto mtg = LoadAnimationMontageResource(tc.ExpectedRef, rig, "", &diag);
            CHECK(mtg != nullptr);
            if (!mtg) {
                std::fprintf(stderr, "[FAIL] %s montage load: %s\n", tc.Label, diag.c_str());
                continue;
            }
            CHECK(mtg->Clip != nullptr);
            if (mtg->Clip) {
                CHECK(!mtg->Clip->GetMotionWarpWindows().empty());
            }

            AnimatorInstanceState inst;
            inst.Initialize(prog);
            auto playRes = inst.MontagePlay(mtg);
            CHECK(playRes.PlaybackHandle != 0u);
            inst.StepFixed(1.0f / 60.0f);
            CHECK(inst.IsMontageActive(playRes.PlaybackHandle));
        }

        std::printf("[INFO] GASP Traversal: verified 8/8 Chooser cases, montages, MotionWarpWindows, and playback!\n");
        return g_Failures == 0;
    }

    bool TestGASPWeaponOverlayAndTraversalFade() {
        const std::filesystem::path contentRoot("Samples/GASPAniGym/Content");
        FileSystem::SetAssetDirectory(contentRoot);

        std::string diag;
        auto rig = LoadAnimationSkeleton("characters/UEFN_Mannequin/UEFN_Mannequin_Skeleton.kiteasset", "", &diag);
        CHECK(rig != nullptr && rig->IsValid());
        if (!rig) return false;

        auto prog = LoadCompiledControllerProgram(
            "characters/UEFN_Mannequin/GASP_Mannequin_Controller.kiteasset", rig, "", &diag);
        CHECK(prog != nullptr);
        if (!prog) {
            std::fprintf(stderr, "[FAIL] LoadCompiledControllerProgram: %s\n", diag.c_str());
            return false;
        }

        const int32_t handR = rig->FindBoneIndex("hand_r");
        const int32_t footL = rig->FindBoneIndex("foot_l");
        CHECK(handR >= 0 && footL >= 0);

        AnimatorInstanceState inst;
        inst.Initialize(prog);
        inst.SetBool("IsGrounded", true);
        inst.SetFloat("Speed", 0.0f);
        inst.SetInt("Gait", 0);
        inst.SetFloat("PistolOverlayWeight", 0.0f);
        inst.SetFloat("RifleOverlayWeight", 0.0f);
        for (int i = 0; i < 15; ++i) inst.StepFixed(1.0f / 60.0f);
        const glm::vec3 unarmedHand = glm::vec3(inst.GetGlobalMatrices()[static_cast<size_t>(handR)][3]);
        const glm::vec3 unarmedFoot = glm::vec3(inst.GetGlobalMatrices()[static_cast<size_t>(footL)][3]);

        // Enable Rifle upper-body overlay; verify hand moves significantly while lower body stays grounded.
        inst.SetFloat("RifleOverlayWeight", 1.0f);
        for (int i = 0; i < 45; ++i) inst.StepFixed(1.0f / 60.0f);
        const glm::vec3 rifleHand = glm::vec3(inst.GetGlobalMatrices()[static_cast<size_t>(handR)][3]);
        const glm::vec3 rifleFoot = glm::vec3(inst.GetGlobalMatrices()[static_cast<size_t>(footL)][3]);
        const float handDelta = glm::length(rifleHand - unarmedHand);
        const float footDelta = glm::length(rifleFoot - unarmedFoot);
        CHECK(handDelta > 0.05f);
        CHECK(footDelta < 0.25f);

        // Compile & trigger weapon fire montage on UpperBodySlot.
        auto mtgFire = LoadAnimationMontageResource(
            "characters/UEFN_Mannequin/montages/MTG_GASP_Rifle_Fire.kiteasset", rig, "", &diag);
        CHECK(mtgFire != nullptr);
        if (mtgFire) {
            auto playRes = inst.MontagePlay(mtgFire);
            CHECK(playRes.PlaybackHandle != 0u);
            inst.StepFixed(1.0f / 60.0f);
            CHECK(inst.IsMontageActive(playRes.PlaybackHandle));
        }

        // Verify fading overlay weight back to 0.0 during traversal restores unarmed upper-body pose.
        inst.SetBool("IsTraversing", true);
        inst.SetFloat("RifleOverlayWeight", 0.0f);
        for (int i = 0; i < 45; ++i) inst.StepFixed(1.0f / 60.0f);
        const glm::vec3 fadedHand = glm::vec3(inst.GetGlobalMatrices()[static_cast<size_t>(handR)][3]);
        const float fadeBackDist = glm::length(fadedHand - unarmedHand);
        CHECK(fadeBackDist < handDelta);

        std::printf("[INFO] GASP Weapon Overlay: handDelta=%.3fm footDelta=%.3fm fadeBackDist=%.3fm\n",
                    handDelta, footDelta, fadeBackDist);
        return g_Failures == 0;
    }

    bool RunParallelCrowd(std::vector<AnimatorInstanceState>& actors,
                          int frames,
                          size_t workerCount,
                          double& outTotalMs,
                          double& outAvgMs) {
        const size_t actorCount = actors.size();
        constexpr uint32_t kChunkSize = 8u;
        std::atomic<uint32_t> nextActor{ 0u };
        std::mutex mtx;
        std::condition_variable cvStart;
        std::condition_variable cvDone;
        int curFrame = -1;
        bool stopWorkers = false;
        size_t activeDone = 0u;
        std::vector<std::thread> workers;
        workers.reserve(workerCount);
        for (size_t w = 0; w < workerCount; ++w) {
            workers.emplace_back([&]() {
                int lastSeen = -1;
                constexpr float dt = 1.0f / 60.0f;
                for (;;) {
                    int f = -1;
                    {
                        std::unique_lock<std::mutex> lk(mtx);
                        cvStart.wait(lk, [&]() { return stopWorkers || curFrame != lastSeen; });
                        if (stopWorkers) return;
                        f = curFrame;
                        lastSeen = f;
                    }
                    for (;;) {
                        const uint32_t beg = nextActor.fetch_add(kChunkSize, std::memory_order_relaxed);
                        if (beg >= static_cast<uint32_t>(actorCount)) break;
                        const uint32_t end = std::min<uint32_t>(static_cast<uint32_t>(actorCount), beg + kChunkSize);
                        for (uint32_t i = beg; i < end; ++i) {
                            const float ang = 0.02f * static_cast<float>(f) + 0.1f * static_cast<float>(i);
                            actors[i].SetActorWorldTransform({ std::cos(ang), 0.0f, std::sin(ang) },
                                                             { std::cos(ang), std::sin(ang) });
                            actors[i].StepFixed(dt);
                        }
                    }
                    {
                        std::lock_guard<std::mutex> lk(mtx);
                        if (++activeDone == workerCount) cvDone.notify_one();
                    }
                }
            });
        }

        const auto t0 = std::chrono::steady_clock::now();
        for (int f = 0; f < frames; ++f) {
            {
                std::lock_guard<std::mutex> lk(mtx);
                nextActor.store(0u, std::memory_order_relaxed);
                activeDone = 0u;
                curFrame = f;
            }
            cvStart.notify_all();
            {
                std::unique_lock<std::mutex> lk(mtx);
                cvDone.wait(lk, [&]() { return activeDone == workerCount; });
            }
        }
        const auto t1 = std::chrono::steady_clock::now();
        {
            std::lock_guard<std::mutex> lk(mtx);
            stopWorkers = true;
        }
        cvStart.notify_all();
        for (auto& th : workers) th.join();

        outTotalMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
        outAvgMs = outTotalMs / static_cast<double>(std::max(1, frames));
        return true;
    }

    std::shared_ptr<const CompiledControllerProgram> BuildCanonicalM64CrowdProgram() {
        SkeletonDefinition rigDef;
        rigDef.SchemaVersion = 1u;
        rigDef.Id = "rig-m64-crowd-16";
        rigDef.Name = "M64CrowdRig16";
        auto addBone = [&](const char* name, int parent, glm::vec3 t) {
            Bone b;
            b.Name = name;
            b.ParentID = parent;
            b.LocalTransform = glm::translate(glm::mat4(1.0f), t);
            b.InverseBindMatrix = glm::inverse(b.LocalTransform);
            rigDef.Bones.push_back(std::move(b));
        };
        addBone("root", -1, { 0.0f, 0.0f, 0.0f });
        addBone("pelvis", 0, { 0.0f, 0.95f, 0.0f });
        addBone("spine_01", 1, { 0.0f, 0.25f, 0.0f });
        addBone("spine_02", 2, { 0.0f, 0.25f, 0.0f });
        addBone("head", 3, { 0.0f, 0.25f, 0.0f });
        addBone("upperarm_l", 3, { -0.20f, 0.15f, 0.0f });
        addBone("lowerarm_l", 5, { -0.28f, 0.0f, 0.0f });
        addBone("hand_l", 6, { -0.25f, 0.0f, 0.0f });
        addBone("upperarm_r", 3, { 0.20f, 0.15f, 0.0f });
        addBone("lowerarm_r", 8, { 0.28f, 0.0f, 0.0f });
        addBone("hand_r", 9, { 0.25f, 0.0f, 0.0f });
        addBone("thigh_l", 1, { -0.10f, -0.05f, 0.0f });
        addBone("calf_l", 11, { 0.0f, -0.45f, 0.0f });
        addBone("foot_l", 12, { 0.0f, -0.45f, 0.0f });
        addBone("thigh_r", 1, { 0.10f, -0.05f, 0.0f });
        addBone("foot_r", 14, { 0.0f, -0.90f, 0.0f });
        std::string rigErr;
        auto rig = BuildAnimationSkeleton(rigDef, &rigErr);
        if (!rig) {
            std::fprintf(stderr, "[FAIL] BuildAnimationSkeleton: %s\n", rigErr.c_str());
            return nullptr;
        }

        auto makeClip = [&](const std::string& name, float speedZ) {
            auto clip = std::make_shared<AnimationClip>(name, 1.0f, 30.0f);
            RootMotionConfig rm;
            rm.Mode = RootMotionMode::RootBone;
            clip->SetRootMotion(rm);
            for (const auto& b : rigDef.Bones) {
                const glm::vec3 basePos = glm::vec3(b.LocalTransform[3]);
                AnimationChannel runtimeCh;
                runtimeCh.BoneName = b.Name;
                for (int k = 0; k <= 10; ++k) {
                    const float t = static_cast<float>(k) * 0.1f;
                    glm::vec3 p = basePos;
                    if (b.Name == "root") p.z = speedZ * t;
                    if (b.Name == "foot_l") p.z = std::sin(t * 6.2831853f) * 0.25f;
                    if (b.Name == "foot_r") p.z = -std::sin(t * 6.2831853f) * 0.25f;
                    runtimeCh.Positions.push_back({ t, p });
                    runtimeCh.Rotations.push_back({ t, glm::quat(1.0f, 0.0f, 0.0f, 0.0f) });
                    runtimeCh.Scales.push_back({ t, glm::vec3(1.0f) });
                }
                clip->AddChannel(runtimeCh);
            }
            return std::shared_ptr<const AnimationClip>(clip);
        };

        auto cIdle = makeClip("CrowdIdle", 0.0f);
        auto cWalk = makeClip("CrowdWalk", 2.0f);
        auto cRun = makeClip("CrowdRun", 4.6f);
        auto schema = PoseSearchSchemaDefinition::CreateDefaultPastFutureSchema("pelvis", "foot_l", "foot_r");

        auto makeDb = [&](const std::string& id, const std::string& ref, const std::shared_ptr<const AnimationClip>& clip) {
            PoseSearchDatabaseDefinition dbDef;
            dbDef.Id = id;
            dbDef.Name = id;
            dbDef.SkeletonRef = "M64CrowdRig16.kiteasset";
            dbDef.SampleRate = 30.0f;
            dbDef.PelvisBoneName = "pelvis";
            dbDef.LeftFootBoneName = "foot_l";
            dbDef.RightFootBoneName = "foot_r";
            dbDef.ClipRefs = { ref };
            std::shared_ptr<PoseSearchDatabase> built;
            PoseSearchDatabase::BuildFromClipsWithSchema(dbDef, schema, *rig, { clip }, built, nullptr, nullptr);
            return std::shared_ptr<const PoseSearchDatabase>(built);
        };

        auto dbIdle = makeDb("db_idle", "CrowdIdle", cIdle);
        auto dbWalk = makeDb("db_walk", "CrowdWalk", cWalk);
        auto dbRun = makeDb("db_run", "CrowdRun", cRun);

        ChooserTableDefinition chtDef;
        chtDef.Id = "cht-crowd";
        chtDef.Name = "CHT_Crowd";
        chtDef.Columns = { { "Gait", ChooserColumnKind::Int } };
        chtDef.Rows = {
            { "Idle", 10, ChooserResultKind::PoseSearchDatabase, "db_idle", {}, { { ChooserCellMatchOp::Equal, false, 0 } } },
            { "Walk", 10, ChooserResultKind::PoseSearchDatabase, "db_walk", {}, { { ChooserCellMatchOp::Equal, false, 1 } } },
            { "Run",  10, ChooserResultKind::PoseSearchDatabase, "db_run",  {}, { { ChooserCellMatchOp::Equal, false, 2 } } },
        };
        chtDef.FallbackResultKind = ChooserResultKind::PoseSearchDatabase;
        chtDef.FallbackAssetRef = "db_run";
        auto cht = ChooserTable::Compile(chtDef, nullptr);

        AnimatorControllerDefinition ctrl;
        ctrl.Id = "ctrl-crowd";
        ctrl.Name = "M64CrowdCtrl";
        ctrl.SkeletonRef = "M64CrowdRig16.kiteasset";
        ctrl.CompatibilitySignature = SkeletonDefinition::ComputeSignature(rig->GetBones());
        ctrl.Parameters = {
            { "p-gait", "Gait", AnimatorParameterType::Int, int32_t(0), 0.0f },
            { "p-spd", "Speed", AnimatorParameterType::Float, 0.0f, 0.0f },
        };
        StateDefinition st;
        st.Id = "st-mm";
        st.Name = "MM";
        st.NodeType = AnimationNodeType::MotionMatching;
        st.MotionAssetRef = "db_run";
        st.Loop = true;
        ctrl.States.push_back(st);
        ctrl.EntryStateId = "st-mm";
        PoseGraphNodeDefinition pgSm{ "pg-sm", "SM", "StateMachine" };
        PoseGraphNodeDefinition pgCh{ "pg-ch", "Chooser", "SelectByChooser" };
        pgCh.TargetRef = "CHT_Crowd";
        PoseGraphNodeDefinition pgPh{ "pg-ph", "History", "RecordPoseHistory" };
        pgPh.BlendTimeSeconds = 1.5f;
        PoseGraphNodeDefinition pgOut{ "pg-out", "Out", "OutputPose" };
        ctrl.PoseGraphNodes = { pgSm, pgCh, pgPh, pgOut };
        ctrl.PoseGraphLinks = {
            { "l1", "pg-sm", "pg-ch", "Input" },
            { "l2", "pg-ch", "pg-ph", "Input" },
            { "l3", "pg-ph", "pg-out", "Input" },
        };

        std::unordered_map<std::string, std::shared_ptr<const AnimationClip>> clips = {
            { "CrowdIdle", cIdle }, { "CrowdWalk", cWalk }, { "CrowdRun", cRun }
        };
        ControllerCompileExtras extras;
        extras.PoseSearchDatabases = { { "db_idle", dbIdle }, { "db_walk", dbWalk }, { "db_run", dbRun } };
        extras.ChooserTables = { { "CHT_Crowd", cht } };
        std::string diag;
        auto prog = CompiledControllerProgram::Compile(ctrl, rig, clips, &diag, &extras);
        if (!prog) {
            std::fprintf(stderr, "[FAIL] BuildCanonicalM64CrowdProgram: %s\n", diag.c_str());
        }
        return prog;
    }

    bool TestGASPCrowdBenchmark(bool fullBenchmark) {
        const size_t actorCount = fullBenchmark ? 500u : 32u;
        const int frames = fullBenchmark ? 60 : 10;
        const size_t workerCount = std::max<size_t>(1u, std::min<size_t>(std::thread::hardware_concurrency(), actorCount));

        // 1. Canonical M64 16-bone crowd benchmark (Past+Future Schema + PoseHistory + ChooserTable + BlendStack).
        {
            auto canonProg = BuildCanonicalM64CrowdProgram();
            CHECK(canonProg != nullptr);
            if (!canonProg) return false;
            std::vector<AnimatorInstanceState> actors(actorCount);
            for (size_t i = 0; i < actorCount; ++i) {
                actors[i].Initialize(canonProg);
                actors[i].ConfigureMotionMatchBlendStack(6u, BlendStackCurveMode::Quintic);
                actors[i].SetMotionMatchInterruptMode(MotionMatchInterruptMode::InterruptOnDatabaseChange);
                const int32_t gait = static_cast<int32_t>(i % 3u);
                actors[i].SetInt("Gait", gait);
                const float speed = (gait == 0) ? 0.0f : (gait == 1 ? 2.0f : 4.6f);
                actors[i].SetFloat("Speed", speed);
                PoseSearchQuery q{};
                FillFutureTrajectory(q, { 0.0f, -speed }, { 0.0f, -speed }, { 0.0f, -1.0f }, { 0.0f, -1.0f });
                actors[i].SetMotionMatchQuery(q);
            }
            for (int w = 0; w < 2; ++w) {
                for (size_t i = 0; i < actorCount; ++i) actors[i].StepFixed(1.0f / 60.0f);
            }
            double totalMs = 0.0, avgMs = 0.0;
            RunParallelCrowd(actors, frames, workerCount, totalMs, avgMs);
            std::printf("[INFO] M64 Canonical 16-bone Crowd (%zu actors x %d frames, %zu threads): total=%.2f ms, avg=%.3f ms/frame\n",
                        actorCount, frames, workerCount, totalMs, avgMs);
            CHECK(avgMs <= (fullBenchmark ? 2.5 : 50.0));
        }

        // 2. Full 90-bone UEFN Mannequin stress showcase (5 split DBs + Chooser + PoseHistory + BlendStack + UpperBody layers).
        const std::filesystem::path contentRoot("Samples/GASPAniGym/Content");
        FileSystem::SetAssetDirectory(contentRoot);

        std::string diag;
        auto rig = LoadAnimationSkeleton("characters/UEFN_Mannequin/UEFN_Mannequin_Skeleton.kiteasset", "", &diag);
        CHECK(rig != nullptr && rig->IsValid());
        if (!rig) return false;
        auto prog = LoadCompiledControllerProgram(
            "characters/UEFN_Mannequin/GASP_Mannequin_Controller.kiteasset", rig, "", &diag);
        CHECK(prog != nullptr);
        if (!prog) return false;

        std::vector<AnimatorInstanceState> actors(actorCount);
        std::vector<PoseSearchQuery> queries(actorCount);
        for (size_t i = 0; i < actorCount; ++i) {
            actors[i].Initialize(prog);
            actors[i].ConfigureMotionMatchBlendStack(6u, BlendStackCurveMode::Quintic);
            actors[i].SetMotionMatchInterruptMode(MotionMatchInterruptMode::InterruptOnDatabaseChange);
            actors[i].SetBool("IsGrounded", true);
            actors[i].SetBool("IsCrouching", (i % 5u) == 0u);
            const int32_t gait = static_cast<int32_t>(i % 4u);
            actors[i].SetInt("Gait", gait);
            const float speed = (gait == 0) ? 0.0f : (gait == 1 ? 2.0f : (gait == 2 ? 4.6f : 6.5f));
            actors[i].SetFloat("Speed", speed);
            FillFutureTrajectory(queries[i], { 0.0f, -speed }, { 0.0f, -speed }, { 0.0f, -1.0f }, { 0.0f, -1.0f });
            actors[i].SetMotionMatchQuery(queries[i]);
        }
        for (int w = 0; w < 2; ++w) {
            for (size_t i = 0; i < actorCount; ++i) actors[i].StepFixed(1.0f / 60.0f);
        }

        double totalMs = 0.0, avgMs = 0.0;
        RunParallelCrowd(actors, frames, workerCount, totalMs, avgMs);
        std::printf("[INFO] GASP 90-bone UEFN Crowd (%zu actors x %d frames, %zu threads): total=%.2f ms, avg=%.3f ms/frame\n",
                    actorCount, frames, workerCount, totalMs, avgMs);
        CHECK(avgMs <= (fullBenchmark ? 4.0 : 50.0));
        return g_Failures == 0;
    }

    bool TestZUpRootYawStripping() {
        const std::filesystem::path contentRoot = std::filesystem::path("Samples/GASPAniGym/Content");
        if (!std::filesystem::exists(contentRoot)) {
            std::fprintf(stderr, "[FAIL] Missing %s\n", contentRoot.string().c_str());
            return false;
        }
        FileSystem::SetAssetDirectory(contentRoot);
        std::string diag;
        auto rig = LoadAnimationSkeleton("characters/UEFN_Mannequin/UEFN_Mannequin_Skeleton.kiteasset", "", &diag);
        CHECK(rig != nullptr);
        if (!rig) return false;
        const int32_t rootIdx = rig->FindBoneIndex("root");
        const int32_t pelvisIdx = rig->FindBoneIndex("pelvis");
        CHECK(rootIdx >= 0 && pelvisIdx >= 0);

        auto cArc = LoadAnimationClipResource(
            "characters/UEFN_Mannequin/clips/run/M_Neutral_Run_Arc_Small_L.kiteasset", rig, "", &diag);
        auto cPivot = LoadAnimationClipResource(
            "characters/UEFN_Mannequin/clips/run/M_Neutral_Run_Pivot_F_B_Lfoot.kiteasset", rig, "", &diag);
        CHECK(cArc != nullptr && cPivot != nullptr);
        if (!cArc || !cPivot) return false;

        // Compute bind-pose global orthonormal forward of root.
        std::vector<size_t> evalOrder;
        rig->BuildEvaluationOrder(evalOrder);
        AnimationPose bindPose;
        bindPose.InitFromSkeletonBindPose(*rig);
        std::vector<glm::mat4> bindGlobals(rig->GetBoneCount(), glm::mat4(1.0f));
        bindPose.ComputeGlobalMatricesWithOrder(*rig, evalOrder, bindGlobals);
        auto relFwdXZ = [&](const glm::mat4& curMat, const glm::mat4& bindMat) -> glm::vec2 {
            auto ortho3 = [](const glm::mat4& m) {
                return glm::mat3(glm::normalize(glm::vec3(m[0])),
                                 glm::normalize(glm::vec3(m[1])),
                                 glm::normalize(glm::vec3(m[2])));
            };
            const glm::mat3 rDelta = ortho3(curMat) * glm::transpose(ortho3(bindMat));
            const glm::vec3 f = rDelta * glm::vec3(0.0f, 0.0f, 1.0f);
            const glm::vec2 h(f.x, f.z);
            const float l = glm::length(h);
            return l > 1e-6f ? (h / l) : glm::vec2(0.0f, 1.0f);
        };

        // 1. Single-clip AnimatorInstanceState on Z-up rig: root forward stays < 1 deg and total extracted yaw > 0.5 rad.
        const std::unordered_map<std::string, std::shared_ptr<const AnimationClip>> clips = {
            { "ArcL", cArc },
            { "Pivot", cPivot }
        };
        float minRootDotSingle = 1.0f;
        float totalExtractedYaw = 0.0f;
        float maxPelvisDeltaDeg = 0.0f;
        for (const char* ref : { "ArcL", "Pivot" }) {
            AnimatorControllerDefinition ctrl;
            ctrl.Id = std::string("ctrl-yaw-") + ref;
            ctrl.Name = ctrl.Id;
            ctrl.SkeletonRef = "characters/UEFN_Mannequin/UEFN_Mannequin_Skeleton.kiteasset";
            ctrl.CompatibilitySignature = SkeletonDefinition::ComputeSignature(rig->GetBones());
            StateDefinition st;
            st.Id = "st-clip";
            st.Name = "Clip";
            st.NodeType = AnimationNodeType::Clip;
            st.MotionAssetRef = ref;
            st.Loop = false;
            ctrl.States.push_back(st);
            ctrl.EntryStateId = "st-clip";
            auto prog = CompiledControllerProgram::Compile(ctrl, rig, clips, &diag);
            CHECK(prog != nullptr);
            if (!prog) continue;
            AnimatorInstanceState inst;
            inst.Initialize(prog);
            constexpr float dt = 1.0f / 60.0f;
            const auto& targetClip = (std::string(ref) == "ArcL") ? cArc : cPivot;
            const int steps = static_cast<int>(std::ceil(targetClip->GetDuration() / dt));
            for (int i = 0; i < steps; ++i) {
                inst.StepFixed(dt);
                const auto rm = inst.ConsumeRootMotionDelta();
                if (std::string(ref) == "ArcL") totalExtractedYaw += rm.YawRadians;
                const auto& mats = inst.GetGlobalMatrices();
                const glm::vec2 rFwd = relFwdXZ(mats[static_cast<size_t>(rootIdx)], bindGlobals[static_cast<size_t>(rootIdx)]);
                minRootDotSingle = std::min(minRootDotSingle, rFwd.y);
                const glm::vec2 pFwd = relFwdXZ(mats[static_cast<size_t>(pelvisIdx)], bindGlobals[static_cast<size_t>(pelvisIdx)]);
                const float pAngDeg = glm::degrees(std::acos(std::clamp(pFwd.y, -1.0f, 1.0f)));
                maxPelvisDeltaDeg = std::max(maxPelvisDeltaDeg, pAngDeg);
            }
        }
        CHECK(minRootDotSingle >= 0.9998f);
        CHECK(std::abs(totalExtractedYaw) > 0.5f);

        // 2. Multi-layer BlendStack with real PoseSearchDatabase containing ArcL & Pivot.
        PoseSearchSchemaDefinition schema = PoseSearchSchemaDefinition::CreateDefaultPastFutureSchema("pelvis", "foot_l", "foot_r");
        PoseSearchDatabaseDefinition dbDef;
        dbDef.Id = "psdb-zup-yaw-test";
        dbDef.Name = "PSDB_ZUpYawTest";
        dbDef.SkeletonRef = "characters/UEFN_Mannequin/UEFN_Mannequin_Skeleton.kiteasset";
        dbDef.SampleRate = 30.0f;
        dbDef.PelvisBoneName = "pelvis";
        dbDef.LeftFootBoneName = "foot_l";
        dbDef.RightFootBoneName = "foot_r";
        dbDef.ClipRefs = { "ArcL", "Pivot" };
        std::shared_ptr<PoseSearchDatabase> db;
        CHECK(PoseSearchDatabase::BuildFromClipsWithSchema(dbDef, schema, *rig, { cArc, cPivot }, db, &diag));
        CHECK(db != nullptr);

        float minRootDotStack = 1.0f;
        uint32_t maxStackLayers = 0u;
        if (db) {
            AnimatorControllerDefinition ctrl;
            ctrl.Id = "ctrl-zup-stack";
            ctrl.Name = "ZUpStack";
            ctrl.SkeletonRef = "characters/UEFN_Mannequin/UEFN_Mannequin_Skeleton.kiteasset";
            ctrl.CompatibilitySignature = SkeletonDefinition::ComputeSignature(rig->GetBones());
            StateDefinition st;
            st.Id = "st-mm";
            st.Name = "MM";
            st.NodeType = AnimationNodeType::MotionMatching;
            st.MotionAssetRef = "psdb-zup-yaw-test";
            st.Loop = true;
            ctrl.States.push_back(st);
            ctrl.EntryStateId = "st-mm";
            ControllerCompileExtras extras;
            extras.PoseSearchDatabases = { { "psdb-zup-yaw-test", db } };
            auto prog = CompiledControllerProgram::Compile(ctrl, rig, clips, &diag, &extras);
            CHECK(prog != nullptr);
            if (prog) {
                AnimatorInstanceState inst;
                inst.Initialize(prog);
                inst.ConfigureMotionMatchBlendStack(6u, BlendStackCurveMode::Quintic);
                inst.SetMotionMatchInterruptMode(MotionMatchInterruptMode::ForceInterrupt);
                for (int i = 0; i < 60; ++i) {
                    PoseSearchQuery q{};
                    if (i < 20) {
                        FillFutureTrajectory(q, { 0.0f, -4.0f }, { -1.5f, -3.8f }, { 0.0f, -1.0f }, { -0.5f, -0.86f });
                    } else {
                        FillFutureTrajectory(q, { 0.0f, -4.0f }, { 0.0f, 4.0f }, { 0.0f, -1.0f }, { 0.0f, 1.0f });
                    }
                    inst.SetMotionMatchQuery(q);
                    inst.StepFixed(1.0f / 60.0f);
                    maxStackLayers = std::max(maxStackLayers, inst.GetMotionMatchBlendStack().GetActiveLayerCount());
                    const auto& mats = inst.GetGlobalMatrices();
                    const glm::vec2 rFwd = relFwdXZ(mats[static_cast<size_t>(rootIdx)], bindGlobals[static_cast<size_t>(rootIdx)]);
                    minRootDotStack = std::min(minRootDotStack, rFwd.y);
                }
            }
        }
        CHECK(minRootDotStack >= 0.9998f);
        CHECK(maxStackLayers >= 2u);

        std::printf("[INFO] Z-Up Root Yaw Strip: singleMinDot=%.6f stackMinDot=%.6f arcYaw=%.3frad maxStackLayers=%u maxPelvisDeg=%.1f\n",
                    minRootDotSingle, minRootDotStack, totalExtractedYaw, maxStackLayers, maxPelvisDeltaDeg);
        return g_Failures == 0;
    }

    bool TestGASPTurn180LocalFrameRootMotion() {
        FileSystem::SetAssetDirectory(std::filesystem::path("Samples/GASPAniGym/Content"));
        std::string diag;
        auto rig = LoadAnimationSkeleton("characters/UEFN_Mannequin/UEFN_Mannequin_Skeleton.kiteasset", "", &diag);
        CHECK(rig != nullptr && rig->IsValid());
        if (!rig) return false;

        const std::string clipRef = "characters/UEFN_Mannequin/clips/run/M_Neutral_Run_Turn_L_180_Lfoot.kiteasset";
        auto turnClip = LoadAnimationClipResource(clipRef, rig, "", &diag);
        CHECK(turnClip != nullptr);
        if (!turnClip) {
            std::fprintf(stderr, "[FAIL] Load turnClip: %s\n", diag.c_str());
            return false;
        }

        AnimatorControllerDefinition ctrl;
        ctrl.SchemaVersion = 1u;
        ctrl.Id = GenerateAnimationId();
        ctrl.Name = "Turn180RMTest";
        ctrl.SkeletonRef = "characters/UEFN_Mannequin/UEFN_Mannequin_Skeleton.kiteasset";
        ctrl.CompatibilitySignature = SkeletonDefinition::ComputeSignature(rig->GetBones());
        StateDefinition st;
        st.Id = "st-turn";
        st.Name = "Turn180";
        st.NodeType = AnimationNodeType::Clip;
        st.MotionAssetRef = clipRef;
        st.Loop = false;
        ctrl.States.push_back(st);
        ctrl.EntryStateId = "st-turn";

        std::unordered_map<std::string, std::shared_ptr<const AnimationClip>> clips{ { clipRef, turnClip } };
        auto prog = CompiledControllerProgram::Compile(ctrl, rig, clips, &diag);
        CHECK(prog != nullptr);
        if (!prog) return false;

        AnimatorInstanceState inst;
        inst.Initialize(prog);

        constexpr float dt = 1.0f / 60.0f;
        glm::vec3 worldPos(0.0f);
        float worldYaw = 0.0f;
        float postTurnLocalZSum = 0.0f;
        float preApexWorldZDelta = 0.0f;
        float postApexWorldZDelta = 0.0f;
        int nanCount = 0;

        for (int tick = 0; tick < 168; ++tick) { // 2.8s @ 60Hz
            const float t = tick * dt;
            inst.StepFixed(dt);
            const RootMotionDelta rm = inst.ConsumeRootMotionDelta();
            if (!std::isfinite(rm.LocalTranslation.x) || !std::isfinite(rm.LocalTranslation.y) ||
                !std::isfinite(rm.LocalTranslation.z) || !std::isfinite(rm.YawRadians)) {
                ++nanCount;
                continue;
            }
            const glm::quat qYaw = glm::angleAxis(worldYaw, glm::vec3(0.0f, 1.0f, 0.0f));
            const glm::vec3 worldDelta = qYaw * rm.LocalTranslation;
            worldPos += worldDelta;
            worldYaw += rm.YawRadians;

            if (t >= 0.1f && t <= 0.85f) preApexWorldZDelta += worldDelta.z;
            if (t >= 1.3f && t <= 2.6f) postApexWorldZDelta += worldDelta.z;
            if (t >= 2.0f && t <= 2.6f) postTurnLocalZSum += rm.LocalTranslation.z;
        }

        const bool yawOk = std::abs(std::abs(worldYaw) - 3.14159265f) < 0.25f;
        const bool localFwdSignOk = std::abs(postTurnLocalZSum) > 0.5f;
        const bool reversedTravelOk = (preApexWorldZDelta * postApexWorldZDelta) < -0.5f;
        std::printf("[INFO] Turn180 RM: totalYaw=%.3frad preApexZ=%.3fm postApexZ=%.3fm postTurnLocalZ=%.3fm nan=%d\n",
                    worldYaw, preApexWorldZDelta, postApexWorldZDelta, postTurnLocalZSum, nanCount);
        CHECK(nanCount == 0);
        CHECK(yawOk);
        CHECK(localFwdSignOk);
        CHECK(reversedTravelOk);
        return g_Failures == 0;
    }

    bool TestGASPFullFidelityStack() {
        const std::filesystem::path contentRoot = std::filesystem::path("Samples/GASPAniGym/Content");
        FileSystem::SetAssetDirectory(contentRoot);
        std::string err;
        auto skel = LoadAnimationSkeleton("characters/UEFN_Mannequin/UEFN_Mannequin_Skeleton.kiteasset", "", &err);
        CHECK(skel != nullptr);
        if (!skel) return false;
        auto prog = LoadCompiledControllerProgram("characters/UEFN_Mannequin/GASP_Mannequin_Controller.kiteasset", skel, "", &err);
        CHECK(prog != nullptr);
        if (!prog) return false;

        // Verify all 4 inline procedural stages are compiled cleanly.
        const bool hasOffsetRoot = prog->HasInlineProceduralStage(InlineProc_OffsetRootBone);
        const bool hasWarp = prog->HasInlineProceduralStage(InlineProc_LocomotionWarping);
        const bool hasFootIK = prog->HasInlineProceduralStage(InlineProc_FootIK);
        const bool hasLookAt = prog->HasInlineProceduralStage(InlineProc_LookAtIK);
        CHECK(hasOffsetRoot && hasWarp && hasFootIK && hasLookAt);

        // 1. Verify RecordPoseHistory runs BEFORE ApplyOffsetRootBone in compiled PoseVM ops.
        int32_t historyOpIdx = -1;
        int32_t offsetRootOpIdx = -1;
        for (size_t i = 0; i < prog->Ops.size(); ++i) {
            if (prog->Ops[i].Kind == CompiledPoseOpKind::RecordPoseHistory && historyOpIdx < 0) {
                historyOpIdx = static_cast<int32_t>(i);
            } else if (prog->Ops[i].Kind == CompiledPoseOpKind::ApplyOffsetRootBone && offsetRootOpIdx < 0) {
                offsetRootOpIdx = static_cast<int32_t>(i);
            }
        }
        CHECK(historyOpIdx >= 0 && offsetRootOpIdx >= 0 && historyOpIdx < offsetRootOpIdx);

        // Verify LeanLeft / LeanRight additive layers compiled.
        CHECK(prog->LayerLookup.find("LeanLeft") != prog->LayerLookup.end());
        CHECK(prog->LayerLookup.find("LeanRight") != prog->LayerLookup.end());

        // 2. Verify masked LeanLeft additive layer leaves pelvis/legs/head untouched while rotating spine_03.
        {
            AnimatorInstanceState instNoLean, instLean;
            instNoLean.Initialize(prog);
            instLean.Initialize(prog);
            for (auto* s : { &instNoLean, &instLean }) {
                s->SetBool("IsGrounded", true);
                s->SetBool("IsCrouching", false);
                s->SetBool("StrafeMode", false);
                s->SetBool("IsPivoting", false);
                s->SetBool("IsStarting", false);
                s->SetInt("Gait", 0);
                s->SetFloat("Speed", 0.0f);
                s->SetFloat("LeanRightWeight", 0.0f);
            }
            instNoLean.SetFloat("LeanLeftWeight", 0.0f);
            instLean.SetFloat("LeanLeftWeight", 0.8f);
            for (int i = 0; i < 20; ++i) {
                instNoLean.StepFixed(1.0f / 60.0f);
                instLean.StepFixed(1.0f / 60.0f);
            }
            const auto& p0 = instNoLean.GetCurrentPose().Transforms;
            const auto& p1 = instLean.GetCurrentPose().Transforms;
            auto boneDiff = [&](const char* name) -> float {
                const int32_t idx = skel->FindBoneIndex(name);
                if (idx < 0 || static_cast<size_t>(idx) >= p0.size() || static_cast<size_t>(idx) >= p1.size()) {
                    return -1.0f;
                }
                const auto& a = p0[static_cast<size_t>(idx)];
                const auto& b = p1[static_cast<size_t>(idx)];
                const float td = glm::length(a.Translation - b.Translation);
                const float qDot = std::clamp(std::abs(glm::dot(glm::normalize(a.Rotation), glm::normalize(b.Rotation))), 0.0f, 1.0f);
                const float rd = 2.0f * std::acos(qDot);
                return std::max(td, rd);
            };
            const float dPelvis = boneDiff("pelvis");
            const float dThighL = boneDiff("thigh_l");
            const float dThighR = boneDiff("thigh_r");
            const float dFootL = boneDiff("foot_l");
            const float dFootR = boneDiff("foot_r");
            const float dHead = boneDiff("head");
            const float dSpine3 = boneDiff("spine_03");
            std::printf("[INFO] LeanMask check: pelvis=%.6f thighL=%.6f thighR=%.6f footL=%.6f footR=%.6f head=%.6f spine03=%.5f\n",
                        dPelvis, dThighL, dThighR, dFootL, dFootR, dHead, dSpine3);
            CHECK(dPelvis >= 0.0f && dPelvis < 1e-4f);
            CHECK(dThighL >= 0.0f && dThighL < 1e-4f);
            CHECK(dThighR >= 0.0f && dThighR < 1e-4f);
            CHECK(dFootL >= 0.0f && dFootL < 1e-4f);
            CHECK(dFootR >= 0.0f && dFootR < 1e-4f);
            CHECK(dHead >= 0.0f && dHead < 1e-4f);
            CHECK(dSpine3 > 1e-3f);
        }

        // 3. Tick-1 Idle guard: fresh instance with Gait=0, Speed=0, UsePoseFeatures=false selects clip 0 (Stand_Idle_Loop).
        {
            AnimatorInstanceState idleInst;
            idleInst.Initialize(prog);
            idleInst.SetMotionMatchBlendMode(MotionMatchBlendMode::DeadBlend);
            idleInst.SetDeadBlendDecayRate(10.0f);
            idleInst.SetBool("IsGrounded", true);
            idleInst.SetBool("IsCrouching", false);
            idleInst.SetBool("StrafeMode", false);
            idleInst.SetBool("IsPivoting", false);
            idleInst.SetBool("IsStarting", false);
            idleInst.SetInt("Gait", 0);
            idleInst.SetFloat("Speed", 0.0f);
            PoseSearchQuery idleQ{};
            idleQ.UsePoseFeatures = false;
            FillFutureTrajectory(idleQ, glm::vec2(0.0f), glm::vec2(0.0f), glm::vec2(0.0f, 1.0f), glm::vec2(0.0f, 1.0f));
            idleInst.SetMotionMatchQuery(idleQ);
            idleInst.StepFixed(1.0f / 60.0f);
            const auto idleDb = idleInst.GetActivePoseSearchDatabase();
            const int32_t idleClip = idleInst.GetMotionMatchActiveClipIndex();
            std::printf("[INFO] Tick-1 Idle guard: db=%s clipIdx=%d\n",
                        idleDb ? idleDb->GetName().c_str() : "<null>", idleClip);
            CHECK(idleDb && idleDb->GetName() == "PSDB_GASP_Idle");
            CHECK(idleClip == 0);
        }

        // Verify DeadBlend + WalkStart chooser resolution + Lean + LookAtIK axis direction.
        AnimatorInstanceState inst;
        inst.Initialize(prog);
        inst.SetMotionMatchBlendMode(MotionMatchBlendMode::DeadBlend);
        inst.SetDeadBlendDecayRate(10.0f);
        inst.SetBool("IsGrounded", true);
        inst.SetBool("IsCrouching", false);
        inst.SetBool("StrafeMode", false);
        inst.SetBool("IsPivoting", false);
        inst.SetBool("IsStarting", true);
        inst.SetInt("Gait", 1);
        inst.SetFloat("Speed", 1.2f);

        PoseSearchQuery q{};
        FillFutureTrajectory(q, glm::vec2(0.0f, 1.0f), glm::vec2(0.0f, 1.85f), glm::vec2(0.0f, 1.0f), glm::vec2(0.0f, 1.0f));
        inst.SetMotionMatchQuery(q);
        for (int i = 0; i < 6; ++i) inst.StepFixed(1.0f / 60.0f);

        const auto activeDb = inst.GetActivePoseSearchDatabase();
        const bool sawWalkStart = activeDb && activeDb->GetName() == "PSDB_GASP_Walk_Start";
        CHECK(sawWalkStart);

        // Exercise LeanLeft / LeanRight additive layers & head-only LookAtIK right-side target (+X actor).
        inst.SetFloat("LeanLeftWeight", 0.6f);
        inst.SetFloat("LeanRightWeight", 0.0f);
        inst.StepFixed(1.0f / 60.0f);
        AnimationPose basePose = inst.GetCurrentPose();
        int32_t headIdx = skel->FindBoneIndex("head");
        CHECK(headIdx >= 0);

        PoseEvalScratch scratch;
        OffsetRootBoneConfig orbCfg;
        orbCfg.Enabled = true;
        orbCfg.RootBoneName = "root";
        OffsetRootBoneRuntimeState orbState;

        LocomotionWarpingConfig lwCfg;
        lwCfg.Enabled = true;
        lwCfg.PelvisBoneName = "pelvis";
        lwCfg.SpineRootBoneName = "spine_01";
        lwCfg.EnablePelvisSpring = true;
        lwCfg.EnableFootRoll = true;
        LocomotionWarpingRuntimeState lwState;

        LookAtIKConfig lookCfg;
        lookCfg.Enabled = true;
        lookCfg.MasterWeight = 0.35f;
        lookCfg.SmoothSpeed = 0.0f; // instant for deterministic check
        lookCfg.LocalForwardAxis = glm::vec3(0.0f, -1.0f, 0.0f);
        lookCfg.LocalUpAxis = glm::vec3(1.0f, 0.0f, 0.0f);
        lookCfg.Bones = {
            { "head", 0.55f, 0.55f, 0.20f }
        };
        LookAtIKRuntimeState lookState;
        PoseEvalContext ctx{};
        ctx.FixedDt = 1.0f / 60.0f;
        ctx.IsGrounded = true;
        ctx.OffsetRootConfig = &orbCfg;
        ctx.OffsetRootState = &orbState;
        ctx.LocomotionWarpConfig = &lwCfg;
        ctx.LocomotionWarpState = &lwState;
        ctx.LookAtIK = &lookCfg;
        ctx.LookAtIKState = &lookState;
        ctx.LookAtTargetActive = true;
        ctx.LookAtTargetLocal = glm::vec3(4.0f, 1.65f, 4.0f);

        std::vector<glm::mat4> gBefore, gAfter;
        basePose.ComputeGlobalMatricesWithOrder(*skel, prog->EvalOrder, gBefore);
        inst.UpdateAndPrune(1.0f / 60.0f, scratch, 0);
        inst.ExecuteActiveOps(scratch, 0, nullptr, &ctx);
        inst.GetCurrentPose().ComputeGlobalMatricesWithOrder(*skel, prog->EvalOrder, gAfter);

        bool allFinite = true;
        for (const auto& m : gAfter) {
            for (int c = 0; c < 4; ++c) {
                for (int r = 0; r < 4; ++r) {
                    if (!std::isfinite(m[c][r])) allFinite = false;
                }
            }
        }
        CHECK(allFinite);

        // With LocalForwardAxis=(0,-1,0), actor-forward is bone-local -Y. Check head rotated toward target X > 0.
        const glm::vec3 fwdBefore = glm::normalize(glm::mat3(gBefore[static_cast<size_t>(headIdx)]) * glm::vec3(0.0f, -1.0f, 0.0f));
        const glm::vec3 fwdAfter = glm::normalize(glm::mat3(gAfter[static_cast<size_t>(headIdx)]) * glm::vec3(0.0f, -1.0f, 0.0f));
        std::printf("[INFO] GASP Full Stack: stages=(ORB=%d Warp=%d FootIK=%d LookAt=%d) historyOp=%d orbOp=%d walkStart=%d headFwd=(%.3f,%.3f,%.3f)->(%.3f,%.3f,%.3f)\n",
                    hasOffsetRoot, hasWarp, hasFootIK, hasLookAt, historyOpIdx, offsetRootOpIdx, sawWalkStart,
                    fwdBefore.x, fwdBefore.y, fwdBefore.z, fwdAfter.x, fwdAfter.y, fwdAfter.z);
        CHECK(fwdAfter.x > fwdBefore.x); // Turned toward +X target!

        // 4. Full-stack 2.5s straight Run cadence probe (DeadBlend + synced OffsetRootBone + LocomotionWarping + LookAtIK).
        {
            AnimatorInstanceState runInst;
            runInst.Initialize(prog);
            runInst.ConfigureMotionMatchBlendStack(6u, BlendStackCurveMode::Quintic);
            runInst.SetMotionMatchBlendMode(MotionMatchBlendMode::DeadBlend);
            runInst.SetDeadBlendDecayRate(10.0f);
            runInst.SetMotionMatchInterruptMode(MotionMatchInterruptMode::InterruptOnDatabaseChange);

            const int32_t pIdx = skel->FindBoneIndex("pelvis");
            const int32_t flIdx = skel->FindBoneIndex("foot_l");
            const int32_t frIdx = skel->FindBoneIndex("foot_r");
            CHECK(pIdx >= 0 && flIdx >= 0 && frIdx >= 0);

            OffsetRootBoneConfig rOrbCfg;
            rOrbCfg.Enabled = true;
            rOrbCfg.RootBoneName = "root";
            rOrbCfg.MaxTranslationOffset = 0.10f;
            rOrbCfg.MaxYawOffsetRadians = 0.35f;
            rOrbCfg.TranslationReleaseRate = 8.0f;
            rOrbCfg.YawReleaseRate = 10.0f;
            rOrbCfg.SpeedReleaseScale = 1.8f;
            OffsetRootBoneRuntimeState rOrbState;

            LocomotionWarpingConfig rLwCfg;
            rLwCfg.Enabled = true;
            rLwCfg.PelvisBoneName = "pelvis";
            rLwCfg.SpineRootBoneName = "spine_01";
            rLwCfg.ReferenceClipSpeed = 5.0f;
            rLwCfg.StrideWeight = 0.45f;
            rLwCfg.OrientationWeight = 0.80f;
            rLwCfg.HipHeightCompensationScale = 0.05f;
            rLwCfg.EnableFootLocking = true;
            rLwCfg.LockCurveThreshold = 0.50f;
            rLwCfg.LockReleaseBlendRate = 24.0f;
            rLwCfg.MaxFootLockDistance = 0.20f;
            rLwCfg.EnablePelvisSpring = true;
            rLwCfg.PelvisSpringStiffness = 260.0f;
            rLwCfg.PelvisSpringDampingRatio = 1.0f;
            rLwCfg.MaxPelvisSpringOffset = 0.08f;
            rLwCfg.EnableFootRoll = true;
            rLwCfg.MaxFootRollRadians = 0.18f;
            rLwCfg.Feet = {
                { "LeftFoot", "thigh_l", "calf_l", "foot_l", "FootLock_L", glm::vec3(0.0f, -1.0f, 0.0f), 0.995f, 1.0f },
                { "RightFoot", "thigh_r", "calf_r", "foot_r", "FootLock_R", glm::vec3(0.0f, 1.0f, 0.0f), 0.995f, 1.0f }
            };
            LocomotionWarpingRuntimeState rLwState;

            LookAtIKConfig rLookCfg = lookCfg;
            rLookCfg.SmoothSpeed = 8.0f;
            LookAtIKRuntimeState rLookState;

            constexpr float rDt = 1.0f / 60.0f;
            constexpr int rTicks = 150; // 2.5s @ 60Hz
            glm::vec3 actorWorldPos(0.0f);
            float actorYaw = 0.0f;
            RootMotionDelta prevConsumedRM{};
            uint32_t jumpsAt10 = 0u;
            uint32_t runNanCount = 0u;
            float maxFootLRelZ = -10.0f;
            float maxFootRRelZ = -10.0f;
            PoseEvalScratch rScratch;

            for (int tick = 0; tick < rTicks; ++tick) {
                const glm::quat actorRot = glm::angleAxis(actorYaw, glm::vec3(0.0f, 1.0f, 0.0f));
                const glm::vec3 actorFwd3 = actorRot * glm::vec3(0.0f, 0.0f, 1.0f);
                const glm::vec2 actorFwdXZ(actorFwd3.x, actorFwd3.z);
                const glm::vec3 groundVel = prevConsumedRM.HasMotion
                    ? (actorRot * prevConsumedRM.LocalTranslation) / rDt
                    : actorFwd3 * 5.0f;

                // Apply previous tick's consumed root motion identically to SceneCharacterBridge.
                if (prevConsumedRM.HasMotion) {
                    actorWorldPos += actorRot * prevConsumedRM.LocalTranslation;
                    actorYaw += prevConsumedRM.YawRadians;
                }
                const glm::quat updatedRot = glm::angleAxis(actorYaw, glm::vec3(0.0f, 1.0f, 0.0f));
                const glm::vec3 updatedFwd3 = updatedRot * glm::vec3(0.0f, 0.0f, 1.0f);
                const glm::vec2 updatedFwdXZ(updatedFwd3.x, updatedFwd3.z);
                const glm::mat4 actorWorldMat = glm::translate(glm::mat4(1.0f), actorWorldPos) * glm::mat4_cast(updatedRot);

                runInst.SetActorWorldTransform(actorWorldPos, updatedFwdXZ);
                runInst.SetBool("IsGrounded", true);
                runInst.SetBool("IsCrouching", false);
                runInst.SetBool("StrafeMode", false);
                runInst.SetBool("IsPivoting", false);
                runInst.SetBool("IsStarting", false);
                runInst.SetInt("Gait", 2);
                runInst.SetFloat("Speed", 5.0f);
                runInst.SetFloat("LeanLeftWeight", 0.0f);
                runInst.SetFloat("LeanRightWeight", 0.0f);

                PoseSearchQuery rq{};
                if (const auto& rDb = runInst.GetActivePoseSearchDatabase()) {
                    runInst.BuildMotionMatchQueryFromHistory(rDb->GetSchema(), rq);
                }
                FillFutureTrajectory(rq, updatedFwdXZ * 5.0f, updatedFwdXZ * 5.0f, updatedFwdXZ, updatedFwdXZ);
                runInst.SetMotionMatchQuery(rq);

                PoseEvalContext rCtx{};
                rCtx.FixedDt = rDt;
                rCtx.IsGrounded = true;
                rCtx.ActorWorldPosD = glm::dvec3(actorWorldPos);
                rCtx.ActorWorldMatrix = actorWorldMat;
                rCtx.GroundVelocityWorld = glm::vec3(groundVel.x, 0.0f, groundVel.z);
                rCtx.HasRootMotionOverride = true;
                rCtx.RootMotionLocalTranslation = prevConsumedRM.HasMotion ? prevConsumedRM.LocalTranslation : glm::vec3(0.0f);
                rCtx.RootMotionYawRadians = prevConsumedRM.HasMotion ? prevConsumedRM.YawRadians : 0.0f;
                rCtx.OffsetRootConfig = &rOrbCfg;
                rCtx.OffsetRootState = &rOrbState;
                rCtx.LocomotionWarpConfig = &rLwCfg;
                rCtx.LocomotionWarpState = &rLwState;
                rCtx.LookAtIK = &rLookCfg;
                rCtx.LookAtIKState = &rLookState;
                rCtx.LookAtTargetActive = true;
                rCtx.LookAtTargetLocal = glm::vec3(0.0f, 1.65f, 6.0f);

                runInst.UpdateAndPrune(rDt, rScratch, 0);
                runInst.ExecuteActiveOps(rScratch, 0, nullptr, &rCtx);
                prevConsumedRM = runInst.ConsumeRootMotionDelta();

                if (tick == 10) {
                    jumpsAt10 = runInst.GetMotionMatchJumpCount();
                }
                const auto& gm = runInst.GetGlobalMatrices();
                if (pIdx >= 0 && flIdx >= 0 && frIdx >= 0 &&
                    static_cast<size_t>(std::max({ pIdx, flIdx, frIdx })) < gm.size()) {
                    const glm::vec3 pp(gm[static_cast<size_t>(pIdx)][3]);
                    const glm::vec3 fl(gm[static_cast<size_t>(flIdx)][3]);
                    const glm::vec3 fr(gm[static_cast<size_t>(frIdx)][3]);
                    if (!std::isfinite(pp.x) || !std::isfinite(pp.y) || !std::isfinite(pp.z) ||
                        !std::isfinite(fl.x) || !std::isfinite(fl.y) || !std::isfinite(fl.z) ||
                        !std::isfinite(fr.x) || !std::isfinite(fr.y) || !std::isfinite(fr.z)) {
                        ++runNanCount;
                    } else if (tick >= 10) {
                        maxFootLRelZ = std::max(maxFootLRelZ, fl.z - pp.z);
                        maxFootRRelZ = std::max(maxFootRRelZ, fr.z - pp.z);
                    }
                }
            }
            const uint32_t runJumps = runInst.GetMotionMatchJumpCount() - jumpsAt10;
            std::printf("[INFO] Full-Stack 2.5s Run Probe: runJumps=%u (at10=%u total=%u) maxFootLRelZ=%.3fm maxFootRRelZ=%.3fm nan=%u\n",
                        runJumps, jumpsAt10, runInst.GetMotionMatchJumpCount(), maxFootLRelZ, maxFootRRelZ, runNanCount);
            CHECK(runNanCount == 0u);
            CHECK(runJumps <= 2u);
            CHECK(maxFootLRelZ > 0.20f && maxFootRRelZ > 0.20f);
        }

        return g_Failures == 0;
    }

} // namespace

int main(int argc, char** argv) {
    bool runBenchmark = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--benchmark") runBenchmark = true;
    }
    std::printf("=== KiteM64GASPShowcaseTests ===\n");
    if (runBenchmark) {
        TestGASPCrowdBenchmark(true);
    } else {
        TestGASP12sSmoothnessProbe();
        TestGASPTraversalChooserAndMontages();
        TestGASPWeaponOverlayAndTraversalFade();
        TestZUpRootYawStripping();
        TestGASPTurn180LocalFrameRootMotion();
        TestGASPFullFidelityStack();
        TestGASPCrowdBenchmark(false);
    }
    if (g_Failures == 0) {
        std::printf("[PASS] All M64 GASP Showcase tests passed!\n");
        return 0;
    }
    std::fprintf(stderr, "[FAIL] %d failure(s)\n", g_Failures);
    return 1;
}
