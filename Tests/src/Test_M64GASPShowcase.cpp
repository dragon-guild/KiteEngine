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
#include <Kite/PoseHistory.hpp>
#include <Kite/PoseSearchDatabase.hpp>
#include <Kite/PoseSearchSchema.hpp>

#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <set>
#include <string>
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

        for (int tick = 0; tick < totalTicks; ++tick) {
            const float t = tick * dt;
            glm::vec2 desiredDir(0.0f, -1.0f);
            float desiredSpeed = 0.0f;
            bool crouch = false;
            int32_t gait = 0;
            bool steadyState = false;

            if (t < 1.0f) {
                desiredSpeed = 0.0f; gait = 0; steadyState = (t > 0.35f);
            } else if (t < 2.5f) {
                desiredDir = { 0.0f, -1.0f }; desiredSpeed = 2.0f; gait = 1; steadyState = (t > 1.5f);
            } else if (t < 4.0f) {
                desiredDir = { 0.0f, -1.0f }; desiredSpeed = 4.6f; gait = 2; steadyState = (t > 3.0f);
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
            if (desiredSpeed > 0.1f) {
                worldFwd = NormalizeXZ(glm::mix(worldFwd, desiredDir, 1.0f - std::exp(-7.5f * dt)), worldFwd);
            }

            inst.SetActorWorldTransform(worldPos, worldFwd);
            inst.SetBool("IsGrounded", true);
            inst.SetBool("IsCrouching", crouch);
            inst.SetFloat("VerticalVelocity", 0.0f);
            inst.SetFloat("Speed", glm::length(worldVel));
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

        std::printf("[INFO] GASP 12s Probe: observedDBs=%zu poseHistorySamples=%u maxLayers=%u maxPelvisDelta=%.4fm maxFootDelta=%.4fm steadySpikes=%d nanCount=%u\n",
                    observedDbs.size(), inst.GetPoseHistory().GetSampleCount(), maxActiveLayers,
                    maxPelvisDelta, maxFootDelta, steadyStateSpikes, nanCount);
        for (const auto& dbName : observedDbs) {
            std::printf("  - DB: %s\n", dbName.c_str());
        }

        CHECK(observedDbs.contains("PSDB_GASP_Idle"));
        CHECK(observedDbs.contains("PSDB_GASP_Walk"));
        CHECK(observedDbs.contains("PSDB_GASP_Run"));
        CHECK(observedDbs.contains("PSDB_GASP_Sprint"));
        CHECK(observedDbs.contains("PSDB_GASP_Crouch"));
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

} // namespace

int main() {
    std::printf("=== KiteM64GASPShowcaseTests ===\n");
    TestGASP12sSmoothnessProbe();
    TestGASPTraversalChooserAndMontages();
    TestGASPWeaponOverlayAndTraversalFade();
    if (g_Failures == 0) {
        std::printf("[PASS] All M64 GASP Showcase tests passed!\n");
        return 0;
    }
    std::fprintf(stderr, "[FAIL] %d failure(s)\n", g_Failures);
    return 1;
}
