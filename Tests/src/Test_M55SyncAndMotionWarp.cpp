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

#include <Kite/Scene.hpp>
#include <Kite/Entity.hpp>
#include <Kite/Components.hpp>
#include <Kite/PhysicsComponents.hpp>
#include <Kite/PhysicsScene.hpp>
#include <Kite/PhysicsEngine.hpp>
#include <Kite/ComponentCodec.hpp>
#include <Kite/AnimationComponents.hpp>
#include <Kite/SceneAnimationSystem.hpp>
#include <Kite/Skeleton.hpp>
#include <Kite/AnimationClip.hpp>
#include <Kite/QuantizedAnimationClip.hpp>
#include <Kite/AnimationDefinition.hpp>
#include <Kite/AnimationAssetCodec.hpp>
#include <Kite/AnimationStateMachine.hpp>
#include <Kite/CompiledControllerProgram.hpp>
#include <Kite/Animator.hpp>
#include <Kite/SyncGroupRuntime.hpp>
#include <Kite/MotionWarping.hpp>
#include <Kite/JobSystem.hpp>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

    bool Check(bool condition, const char* message) {
        if (!condition) {
            std::cerr << "FAIL: " << message << "\n";
            return false;
        }
        return true;
    }

    Kite::Bone MakeBone(const std::string& name, int parentId, const glm::vec3& localPos) {
        Kite::Bone b;
        b.Name = name;
        b.ParentID = parentId;
        b.LocalTransform = glm::translate(glm::mat4(1.0f), localPos);
        b.HasExplicitBindTRS = true;
        b.BindTranslation = localPos;
        b.BindRotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        b.BindScale = glm::vec3(1.0f);
        return b;
    }

    std::shared_ptr<Kite::Skeleton> BuildWarpRig() {
        auto rig = std::make_shared<Kite::Skeleton>("M55Wave1Rig");
        const int root = rig->AddBone(MakeBone("Root", -1, glm::vec3(0.0f)));
        const int pelvis = rig->AddBone(MakeBone("Hips", root, glm::vec3(0.0f, 0.9f, 0.0f)));
        rig->AddBone(MakeBone("ChestAnchor", pelvis, glm::vec3(0.0f, 0.4f, 0.25f)));

        const size_t n = rig->GetBoneCount();
        std::vector<glm::mat4> globals(n, glm::mat4(1.0f));
        for (size_t i = 0; i < n; ++i) {
            const auto* b = rig->GetBone(static_cast<int>(i));
            globals[i] = (b->ParentID >= 0)
                ? (globals[static_cast<size_t>(b->ParentID)] * b->LocalTransform)
                : b->LocalTransform;
            if (auto* mut = rig->GetBone(static_cast<int>(i))) {
                mut->InverseBindMatrix = glm::inverse(globals[i]);
            }
        }
        rig->RebuildDerivedData();
        return rig;
    }

    std::shared_ptr<Kite::AnimationClip> BuildSyncClip(const Kite::Skeleton& rig,
                                                       const std::string& name,
                                                       float duration,
                                                       float leftFootTime,
                                                       float rightFootTime,
                                                       const std::string& phaseCurveName,
                                                       float baseCurveScale = 1.0f) {
        auto clip = std::make_shared<Kite::AnimationClip>(name, duration, 30.0f);
        for (size_t i = 0; i < rig.GetBoneCount(); ++i) {
            const auto* b = rig.GetBone(static_cast<int>(i));
            Kite::AnimationChannel ch;
            ch.BoneName = b->Name;
            ch.Positions = { { 0.0f, b->BindTranslation }, { duration, b->BindTranslation } };
            ch.Rotations = { { 0.0f, b->BindRotation }, { duration, b->BindRotation } };
            ch.Scales = { { 0.0f, b->BindScale }, { duration, b->BindScale } };
            clip->AddChannel(ch);
        }

        if (leftFootTime >= 0.0f && rightFootTime >= 0.0f) {
            clip->SetSyncMarkers({
                { Kite::GenerateAnimationId(), "LeftFoot", leftFootTime },
                { Kite::GenerateAnimationId(), "RightFoot", rightFootTime }
            });
        }

        if (!phaseCurveName.empty()) {
            Kite::AnimationFloatCurve curve;
            curve.Id = Kite::GenerateAnimationId();
            curve.Name = phaseCurveName;
            curve.Keys = {
                { 0.0f, 0.0f },
                { std::max(0.0f, leftFootTime), 0.25f * baseCurveScale },
                { std::max(0.0f, rightFootTime), 0.75f * baseCurveScale },
                { duration, 1.0f * baseCurveScale }
            };
            clip->SetCurves({ curve });
        }
        return clip;
    }

    std::shared_ptr<Kite::AnimationClip> BuildRootMotionWarpClip(const Kite::Skeleton& rig,
                                                                 const std::string& name,
                                                                 float duration,
                                                                 const std::string& windowName,
                                                                 const std::string& targetName,
                                                                 float winStart,
                                                                 float winEnd,
                                                                 float authoredDistZ,
                                                                 float maxSpeed = 0.0f,
                                                                 float maxYawRate = 0.0f) {
        auto clip = std::make_shared<Kite::AnimationClip>(name, duration, 60.0f);
        for (size_t i = 0; i < rig.GetBoneCount(); ++i) {
            const auto* b = rig.GetBone(static_cast<int>(i));
            Kite::AnimationChannel ch;
            ch.BoneName = b->Name;
            if (b->Name == "Root" && authoredDistZ > 1e-5f) {
                ch.Positions = {
                    { 0.0f, glm::vec3(0.0f) },
                    { winStart, glm::vec3(0.0f) },
                    { winEnd, glm::vec3(0.0f, 0.0f, authoredDistZ) },
                    { duration, glm::vec3(0.0f, 0.0f, authoredDistZ) }
                };
            } else {
                ch.Positions = { { 0.0f, b->BindTranslation }, { duration, b->BindTranslation } };
            }
            ch.Rotations = { { 0.0f, b->BindRotation }, { duration, b->BindRotation } };
            ch.Scales = { { 0.0f, b->BindScale }, { duration, b->BindScale } };
            clip->AddChannel(ch);
        }

        Kite::RootMotionConfig rm;
        rm.Mode = Kite::RootMotionMode::RootBone;
        rm.LocomotionBone = "Root";
        rm.ExtractTranslationX = true;
        rm.ExtractTranslationZ = true;
        rm.ExtractYaw = true;
        clip->SetRootMotion(rm);

        Kite::MotionWarpWindowDefinition win;
        win.Id = Kite::GenerateAnimationId();
        win.WindowName = windowName;
        win.WarpTargetName = targetName;
        win.StartTime = winStart;
        win.EndTime = winEnd;
        win.WarpTranslation = true;
        win.WarpRotation = true;
        win.WarpVertical = false;
        win.MaxTranslationSpeed = maxSpeed;
        win.MaxYawRateRadians = maxYawRate;
        win.WarpWeight = 1.0f;
        clip->SetMotionWarpWindows({ win });
        return clip;
    }

    float ExtractYawYLocal(const glm::quat& qIn) {
        const glm::quat q = glm::normalize(qIn);
        const glm::vec3 fwd = q * glm::vec3(0.0f, 0.0f, 1.0f);
        if (std::abs(fwd.x) + std::abs(fwd.z) < 1e-5f) return 0.0f;
        return std::atan2(fwd.x, fwd.z);
    }

    bool TestSyncGroupRolesAndFallback() {
        std::cout << "[Test] M55-B1.2 SyncGroupRuntime Roles, BlendSpace & Fallback...\n";
        bool ok = true;
        auto rig = BuildWarpRig();

        // Clip A (1.0s): LeftFoot @ 0.20, RightFoot @ 0.70
        // Clip B (2.0s): LeftFoot @ 0.40, RightFoot @ 1.40
        // Clip C (1.5s): NO markers (fallback test)
        auto clipA = BuildSyncClip(*rig, "WalkSlow", 1.0f, 0.20f, 0.70f, "FootPhase");
        auto clipB = BuildSyncClip(*rig, "WalkFast", 2.0f, 0.40f, 1.40f, "FootPhase");
        auto clipC = BuildSyncClip(*rig, "NoMarkers", 1.5f, -1.0f, -1.0f, "");

        // 1. Explicit Leader beats higher-weight Follower
        {
            std::array<Kite::SyncGroupSampleInput, 2> inputs{ {
                { clipA.get(), 0.85f, Kite::SyncGroupRole::Follower },
                { clipB.get(), 0.15f, Kite::SyncGroupRole::Leader }
            } };
            std::array<float, 2> times{};
            float blendedDur = 0.0f;
            size_t leaderIdx = 99u;
            Kite::SyncMarkerPosition leaderPos;

            // Evaluate at B = 0.90s -> halfway between LeftFoot(0.40) and RightFoot(1.40)
            Kite::SyncGroupRuntime::ComputeAlignedSampleTimes(
                inputs, 0.90, false, true, times, blendedDur, &leaderIdx, &leaderPos);

            ok &= Check(leaderIdx == 1u, "Explicit Leader overrides higher-weight Follower");
            ok &= Check(std::abs(times[1] - 0.90f) < 1e-4f, "Leader keeps exact authored time 0.90s");
            ok &= Check(std::abs(times[0] - 0.45f) < 1e-3f, "Follower A aligns to LeftFoot->RightFoot midpoint (0.45s)");
            ok &= Check(leaderPos.HasMarkers && leaderPos.PrevMarkerName == "LeftFoot" && leaderPos.NextMarkerName == "RightFoot",
                        "Leader SyncMarkerPosition reports LeftFoot -> RightFoot interval");
        }

        // 2. Partial/missing markers degrade gracefully to normalized phase without NaN
        {
            std::array<Kite::SyncGroupSampleInput, 2> inputs{ {
                { clipA.get(), 0.6f, Kite::SyncGroupRole::AutoHighestWeight },
                { clipC.get(), 0.4f, Kite::SyncGroupRole::AutoHighestWeight }
            } };
            std::array<float, 2> times{};
            float blendedDur = 0.0f;
            Kite::SyncGroupRuntime::ComputeAlignedSampleTimes(inputs, 0.45, false, true, times, blendedDur);
            ok &= Check(std::isfinite(times[0]) && std::isfinite(times[1]) && std::isfinite(blendedDur),
                        "Missing-marker fallback produces finite sample times");
            ok &= Check(std::abs(times[1] - 0.675f) < 1e-3f,
                        "Markerless clip maps Leader normalized phase (0.45 -> 0.675s)");
        }

        // 3. Compiled BlendSpace1D respects BlendPoint SyncRole inside PoseVM
        {
            Kite::AnimatorControllerDefinition def;
            def.Id = Kite::GenerateAnimationId();
            def.Name = "SyncCtrl";
            def.CompatibilitySignature = Kite::SkeletonDefinition::ComputeSignature(rig->GetBones());

            Kite::ParameterDefinition blendParam;
            blendParam.Id = Kite::GenerateAnimationId();
            blendParam.Name = "Speed";
            blendParam.Type = Kite::AnimatorParameterType::Float;
            blendParam.Default = 0.25f;
            def.Parameters.push_back(blendParam);

            Kite::StateDefinition bs;
            bs.Id = Kite::GenerateAnimationId();
            bs.Name = "Loco1D";
            bs.NodeType = Kite::AnimationNodeType::BlendSpace1D;
            bs.BlendParameterX = "Speed";
            bs.Loop = true;
            bs.SyncGroupName = "Locomotion";

            Kite::BlendClipDefinition p0;
            p0.Id = Kite::GenerateAnimationId();
            p0.Value = 0.0f;
            p0.ClipRef = "clip://A";
            p0.SyncRole = Kite::SyncGroupRole::Follower;

            Kite::BlendClipDefinition p1;
            p1.Id = Kite::GenerateAnimationId();
            p1.Value = 1.0f;
            p1.ClipRef = "clip://B";
            p1.SyncRole = Kite::SyncGroupRole::Leader;

            bs.BlendPoints = { p0, p1 };
            def.EntryStateId = bs.Id;
            def.States.push_back(bs);

            std::unordered_map<std::string, std::shared_ptr<const Kite::AnimationClip>> clips{
                { "clip://A", clipA },
                { "clip://B", clipB }
            };
            std::string diag;
            auto prog = Kite::CompiledControllerProgram::Compile(def, rig, clips, &diag);
            ok &= Check(prog != nullptr && prog->States.size() == 1 && prog->States[0].PointSyncRoles.size() == 2 &&
                        prog->States[0].PointSyncRoles[0] == Kite::SyncGroupRole::Follower &&
                        prog->States[0].PointSyncRoles[1] == Kite::SyncGroupRole::Leader,
                        "ControllerCompiler preserves per-point SyncGroupRole order");
            if (!prog) return false;

            Kite::AnimatorInstanceState inst;
            inst.Initialize(prog);
            Kite::PoseEvalScratch scratch;
            inst.SetFloat("Speed", 0.25f);
            inst.UpdateAndPrune(0.0f, scratch, 0);
            inst.ExecuteActiveOps(scratch, 0, nullptr, nullptr);
            const float f0 = inst.GetCurveValue("FootPhase", -1.0f);
            // Advance half of the 2s leader cycle (~0.90s weighted/unweighted -> check phase continuity > 0.3)
            for (int i = 0; i < 45; ++i) {
                inst.UpdateAndPrune(0.02f, scratch, 0);
                inst.ExecuteActiveOps(scratch, 0, nullptr, nullptr);
            }
            const float f1 = inst.GetCurveValue("FootPhase", -1.0f);
            ok &= Check(std::isfinite(f0) && std::isfinite(f1) && f1 > f0 + 0.2f,
                        "BlendSpace1D with explicit Leader SyncRole evaluates continuously inside PoseVM");
        }
        return ok;
    }

    bool TestCrossStateTransitionSyncMarkerAlignment() {
        std::cout << "[Test] M55-B1.2 Cross-State Transition SyncMarker Alignment...\n";
        bool ok = true;
        auto rig = BuildWarpRig();

        // Walk = 1.0s (LeftFoot @ 0.20, RightFoot @ 0.70)
        // Run  = 0.6s (LeftFoot @ 0.12, RightFoot @ 0.42)
        auto walkClip = BuildSyncClip(*rig, "Walk", 1.0f, 0.20f, 0.70f, "FootPhase", 1.0f);
        auto runClip = BuildSyncClip(*rig, "Run", 0.6f, 0.12f, 0.42f, "FootPhase", 1.0f);

        auto runTransitionTest = [&](Kite::TransitionBlendMode blendMode, double& outTargetTimeAfterEnter) {
            Kite::AnimatorControllerDefinition def;
            def.Id = Kite::GenerateAnimationId();
            def.Name = "SyncTransCtrl";
            def.CompatibilitySignature = Kite::SkeletonDefinition::ComputeSignature(rig->GetBones());

            Kite::ParameterDefinition sprintParam;
            sprintParam.Id = Kite::GenerateAnimationId();
            sprintParam.Name = "Sprint";
            sprintParam.Type = Kite::AnimatorParameterType::Bool;
            sprintParam.Default = false;
            def.Parameters.push_back(sprintParam);

            Kite::StateDefinition walk;
            walk.Id = Kite::GenerateAnimationId();
            walk.Name = "Walk";
            walk.NodeType = Kite::AnimationNodeType::Clip;
            walk.MotionAssetRef = "clip://walk";
            walk.Loop = true;
            walk.SyncGroupName = "Locomotion";
            walk.SyncRole = Kite::SyncGroupRole::AutoHighestWeight;

            Kite::StateDefinition run;
            run.Id = Kite::GenerateAnimationId();
            run.Name = "Run";
            run.NodeType = Kite::AnimationNodeType::Clip;
            run.MotionAssetRef = "clip://run";
            run.Loop = true;
            run.SyncGroupName = "Locomotion";
            run.SyncRole = Kite::SyncGroupRole::AutoHighestWeight;

            Kite::TransitionDefinition tr;
            tr.Id = Kite::GenerateAnimationId();
            tr.FromState = walk.Id;
            tr.ToState = run.Id;
            tr.CrossfadeSeconds = 0.2f;
            tr.BlendMode = blendMode;
            tr.HasExitTime = false;
            Kite::ConditionDefinition cond;
            cond.Parameter = sprintParam.Id;
            cond.Operator = Kite::ConditionOperator::IsTrue;
            tr.AllConditions.push_back(cond);

            def.EntryStateId = walk.Id;
            def.States = { walk, run };
            def.Transitions = { tr };

            std::unordered_map<std::string, std::shared_ptr<const Kite::AnimationClip>> clips{
                { "clip://walk", walkClip },
                { "clip://run", runClip }
            };
            auto prog = Kite::CompiledControllerProgram::Compile(def, rig, clips);
            if (!prog) return false;

            Kite::AnimatorInstanceState inst;
            inst.Initialize(prog);
            Kite::PoseEvalScratch scratch;
            // Advance Walk to t = 0.45s (exact midpoint of LeftFoot=0.20 .. RightFoot=0.70)
            for (int i = 0; i < 45; ++i) {
                inst.UpdateAndPrune(0.01f, scratch, 0);
                inst.ExecuteActiveOps(scratch, 0, nullptr, nullptr);
            }
            const float phaseBefore = inst.GetCurveValue("FootPhase", 0.0f);

            inst.SetBool("Sprint", true);
            inst.UpdateAndPrune(0.01f, scratch, 0);
            inst.ExecuteActiveOps(scratch, 0, nullptr, nullptr);
            const float phaseDuring = inst.GetCurveValue("FootPhase", 0.0f);

            // Finish crossfade and check target phase aligned smoothly (expected midpoint of Run [0.12..0.42] ~= 0.27 + 0.01)
            for (int i = 0; i < 20; ++i) {
                inst.UpdateAndPrune(0.01f, scratch, 0);
                inst.ExecuteActiveOps(scratch, 0, nullptr, nullptr);
            }
            const float phaseAfter = inst.GetCurveValue("FootPhase", 0.0f);
            outTargetTimeAfterEnter = inst.GetCurrentStateTime();

            bool res = Check(std::abs(phaseBefore - 0.50f) < 0.03f, "Walk reached LeftFoot->RightFoot midpoint before transition");
            res &= Check(std::abs(phaseDuring - phaseBefore) < 0.06f,
                         "Transition entered Run at matched SyncMarker phase instead of resetting to t=0");
            res &= Check(std::isfinite(phaseAfter), "Post-transition FootPhase curve remains finite");
            return res;
        };

        double crossfadeTime = 0.0;
        ok &= runTransitionTest(Kite::TransitionBlendMode::Crossfade, crossfadeTime);
        double inertialTime = 0.0;
        ok &= runTransitionTest(Kite::TransitionBlendMode::Inertialize, inertialTime);
        ok &= Check(crossfadeTime > 0.35f && inertialTime > 0.35f,
                    "Both Crossfade and Inertialize transitions advanced past initial matched phase cleanly");
        return ok;
    }

    bool TestMotionWarpSolverMultiStepLWCAndClamps() {
        std::cout << "[Test] M55-B1.2 MotionWarpSolver Multi-Step LWC Precision & Clamps...\n";
        bool ok = true;
        auto rig = BuildWarpRig();

        // 1. Multi-step exact convergence at +100 km LWC offset
        {
            auto clip = BuildRootMotionWarpClip(*rig, "LungeWarp", 0.8f, "Lunge", "Enemy", 0.1f, 0.6f, 2.0f);
            const int rootIdx = rig->FindBoneIndex("Root");
            std::vector<int> boneToChannel;
            clip->BuildBoneChannelMap(*rig, boneToChannel);
            const int chIdx = boneToChannel[static_cast<size_t>(rootIdx)];
            Kite::BoneTransform bindT;
            bindT.Translation = rig->GetBone(rootIdx)->BindTranslation;
            bindT.Rotation = rig->GetBone(rootIdx)->BindRotation;
            bindT.Scale = rig->GetBone(rootIdx)->BindScale;

            glm::dvec3 actorPosD(100000.0, 0.0, -100000.0);
            glm::quat actorRot(1.0f, 0.0f, 0.0f, 0.0f);
            const glm::dvec3 targetPosD(100000.0 + 3.5, 0.0, -100000.0 + 4.2);
            const float targetYawRad = glm::radians(60.0f);
            const Kite::MotionWarpTarget target{
                "Enemy",
                targetPosD,
                glm::angleAxis(targetYawRad, glm::vec3(0.0f, 1.0f, 0.0f)),
                true, true, true
            };
            const std::array<Kite::MotionWarpTarget, 1> targets{ target };

            constexpr float dt = 1.0f / 60.0f;
            bool sawApplied = false;
            for (int tick = 0; tick < 36; ++tick) {
                const double t0 = static_cast<double>(tick) * dt;
                const Kite::RootMotionDelta raw = Kite::MotionWarpSolver::SampleRootMotionRange(
                    *clip, chIdx, bindT, clip->GetRootMotion(), t0, t0 + dt, false);

                Kite::MotionWarpStepInput input;
                input.Clip = clip.get();
                input.LocomotionChannelIndex = chIdx;
                input.LocomotionBindTransform = bindT;
                input.RootMotion = clip->GetRootMotion();
                input.StartTime = t0;
                input.AdvanceTime = dt;
                input.FixedDt = dt;
                input.Loop = false;
                input.ActorWorldPosD = actorPosD;
                input.ActorWorldRotation = actorRot;
                input.Targets = targets;

                const Kite::MotionWarpStepResult step = Kite::MotionWarpSolver::SolveStep(raw, input);
                if (step.Applied) {
                    sawApplied = true;
                }
                actorPosD += glm::dvec3(actorRot * step.WarpedDelta.LocalTranslation);
                actorRot = glm::normalize(glm::angleAxis(step.WarpedDelta.YawRadians, glm::vec3(0.0f, 1.0f, 0.0f)) * actorRot);
            }

            const double posErr = glm::length(actorPosD - targetPosD);
            const float yawErr = std::abs(ExtractYawYLocal(actorRot) - targetYawRad);
            ok &= Check(sawApplied, "MotionWarpSolver activated inside [0.1s, 0.6s] warp window");
            ok &= Check(posErr < 1e-3, "LWC ±100km multi-step MotionWarpSolver converged within < 1mm");
            ok &= Check(yawErr < 1e-3f, "LWC multi-step MotionWarpSolver converged yaw within < 1mrad");
        }

        // 2. Speed & Yaw rate clamps on huge distance + 180-deg turn
        {
            auto clip = BuildRootMotionWarpClip(*rig, "ClampedWarp", 1.0f, "Reach", "Goal", 0.0f, 1.0f, 0.0f, 5.0f, 2.0f);
            clip->SetRootMotion(Kite::RootMotionConfig{}); // Test pure warp generation when authored delta is zero

            const Kite::MotionWarpTarget target{
                "Goal",
                glm::dvec3(0.0, 0.0, -50.0),
                glm::angleAxis(glm::radians(170.0f), glm::vec3(0.0f, 1.0f, 0.0f)),
                true, true, true
            };
            const std::array<Kite::MotionWarpTarget, 1> targets{ target };

            Kite::MotionWarpStepInput input;
            input.Clip = clip.get();
            input.StartTime = 0.0;
            input.AdvanceTime = 0.05;
            input.FixedDt = 0.05f;
            input.ActorWorldPosD = glm::dvec3(0.0);
            input.ActorWorldRotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
            input.Targets = targets;

            const Kite::MotionWarpStepResult res = Kite::MotionWarpSolver::SolveStep(Kite::RootMotionDelta{}, input);
            ok &= Check(res.Applied && res.WarpedDelta.HasMotion, "MotionWarpSolver applies even on zero-authored-delta clip inside window");
            ok &= Check(glm::length(res.WarpedDelta.LocalTranslation) <= 5.0f * 0.05f + 1e-5f,
                        "MaxTranslationSpeed clamped step displacement");
            ok &= Check(std::abs(res.WarpedDelta.YawRadians) <= 2.0f * 0.05f + 1e-5f,
                        "MaxYawRateRadians clamped step yaw delta");
        }

        // 3. Weight = 0 or inactive target leaves raw delta untouched
        {
            auto clip = BuildRootMotionWarpClip(*rig, "ZeroWeight", 1.0f, "W", "Enemy", 0.0f, 1.0f, 1.0f);
            auto wins = clip->GetMotionWarpWindows();
            wins[0].WarpWeight = 0.0f;
            clip->SetMotionWarpWindows(wins);

            const Kite::MotionWarpTarget target{ "Enemy", glm::dvec3(20.0, 0.0, 20.0), glm::quat(1, 0, 0, 0), true, true, true };
            const std::array<Kite::MotionWarpTarget, 1> targets{ target };
            Kite::MotionWarpStepInput input;
            input.Clip = clip.get();
            input.StartTime = 0.1;
            input.AdvanceTime = 0.05;
            input.FixedDt = 0.05f;
            input.Targets = targets;

            Kite::RootMotionDelta raw;
            raw.LocalTranslation = glm::vec3(0.0f, 0.0f, 0.05f);
            raw.HasMotion = true;
            const Kite::MotionWarpStepResult res = Kite::MotionWarpSolver::SolveStep(raw, input);
            ok &= Check(!res.Applied && glm::length(res.WarpedDelta.LocalTranslation - raw.LocalTranslation) < 1e-6f,
                        "Zero-weight warp window preserves raw root motion untouched");
        }
        return ok;
    }

    bool TestSceneMotionWarpComponentPairedSyncAndCodec() {
        std::cout << "[Test] M55-B1.2 Scene MotionWarpTargetComponent Paired Bone Sync & Codec...\n";
        bool ok = true;

        const bool jobInitHere = !Kite::JobSystem::IsInitialized();
        if (jobInitHere) Kite::JobSystem::Init();
        const bool physInitHere = !Kite::PhysicsEngine::IsInitialized();
        if (physInitHere) Kite::PhysicsEngine::Init();

        {
            Kite::PhysicsSettings pSettings;
            pSettings.DeterministicSimulation = true;
            Kite::PhysicsScene physicsScene(pSettings);
            Kite::Scene scene;

            // Ground plane so CharacterController moves cleanly without falling
            auto floorEnt = scene.CreateEntity("Floor");
            floorEnt.AddComponent<Kite::TransformComponent>(glm::vec3(0.0f, -0.5f, 0.0f));
            floorEnt.AddComponent<Kite::RigidBody3D>().MotionType = Kite::BodyMotionType::Static;
            auto& floorCol = floorEnt.AddComponent<Kite::CollisionShape3D>();
            floorCol.ShapeType = Kite::CollisionShapeType::Box;
            floorCol.HalfExtent = glm::vec3(30.0f, 0.5f, 30.0f);

            auto rig = BuildWarpRig();
            auto staticVictimClip = BuildSyncClip(*rig, "VictimStand", 1.0f, 0.2f, 0.7f, "");
            auto lungeClip = BuildRootMotionWarpClip(*rig, "AttackerLunge", 0.8f, "Strike", "VictimBone", 0.05f, 0.55f, 1.5f);

            auto makeSimpleAnimator = [&](const std::string& clipRef, const std::shared_ptr<const Kite::AnimationClip>& clip, bool loop) {
                Kite::AnimatorControllerDefinition def;
                def.Id = Kite::GenerateAnimationId();
                def.Name = clip->GetName() + "_Ctrl";
                def.CompatibilitySignature = Kite::SkeletonDefinition::ComputeSignature(rig->GetBones());
                Kite::StateDefinition st;
                st.Id = Kite::GenerateAnimationId();
                st.Name = "Main";
                st.NodeType = Kite::AnimationNodeType::Clip;
                st.MotionAssetRef = clipRef;
                st.Loop = loop;
                def.EntryStateId = st.Id;
                def.States.push_back(st);
                std::unordered_map<std::string, std::shared_ptr<const Kite::AnimationClip>> clips{ { clipRef, clip } };
                auto prog = Kite::CompiledControllerProgram::Compile(def, rig, clips);
                auto sm = std::make_shared<Kite::AnimationStateMachine>("SM");
                sm->BindCompiledProgram(prog);
                auto anim = std::make_shared<Kite::Animator>(rig);
                anim->SetStateMachine(sm);
                return anim;
            };

            // Victim placed at (2.5, 0.0, 4.0); ChestAnchor bind local offset = (0.0, 1.3, 0.25) -> world X = 2.5, Z = 4.25
            auto victim = scene.CreateEntity("Victim");
            victim.AddComponent<Kite::TransformComponent>(glm::vec3(2.5f, 0.0f, 4.0f));
            victim.AddComponent<Kite::AnimatorComponent>(makeSimpleAnimator("clip://victim", staticVictimClip, true));

            // Attacker starts at (0.0, 0.0, 0.0) with paired bone target + local offset (0, 0, -1.25) -> target XZ (2.5, 3.0)
            auto attacker = scene.CreateEntity("Attacker");
            attacker.AddComponent<Kite::TransformComponent>(glm::vec3(0.0f, 0.0f, 0.0f));
            auto& ac = attacker.AddComponent<Kite::AnimatorComponent>(makeSimpleAnimator("clip://lunge", lungeClip, false));
            ac.ApplyRootMotion = true;
            auto& cc = attacker.AddComponent<Kite::CharacterControllerComponent>();
            cc.ConsumeRootMotion = true;
            auto& mwc = attacker.AddComponent<Kite::MotionWarpTargetComponent>();
            Kite::MotionWarpTargetEntry entry;
            entry.Name = "VictimBone";
            entry.PairedTargetEntityUUID = victim.GetUUID();
            entry.PairedTargetBoneName = "ChestAnchor";
            entry.LocalOffsetFromPaired = glm::vec3(0.0f, 0.0f, -1.25f);
            entry.WarpTranslation = true;
            entry.WarpRotation = true;
            entry.Active = true;
            mwc.Targets.push_back(entry);

            scene.OnRuntimeStart(&physicsScene);
            ok &= Check(cc.RuntimeController != nullptr, "Attacker CharacterController initialized on Scene runtime start");

            bool observedWarpTick = false;
            const Kite::Timestep dt(1.0f / 60.0f);
            for (int tick = 0; tick < 42; ++tick) {
                scene.ExecuteFixedTick(dt, &physicsScene);
                if (attacker.GetComponent<Kite::MotionWarpTargetComponent>().LastStepWarped) {
                    observedWarpTick = true;
                }
            }

            const glm::vec3 finalPos = attacker.GetComponent<Kite::TransformComponent>().Translation;
            const glm::vec2 finalXZ(finalPos.x, finalPos.z);
            const glm::vec2 expectedXZ(2.5f, 3.0f);
            const float xzErr = glm::length(finalXZ - expectedXZ);
            ok &= Check(observedWarpTick, "Scene Step 1B engaged MotionWarpTargetComponent during attack window");
            ok &= Check(xzErr < 0.35f,
                        "Scene CharacterController converged attacker toward paired-bone world target + local offset");
            scene.OnRuntimeStop(&physicsScene);
        }

        // Reflected Codec YAML/PropertyTree round-trip + LWC double precision + CopyComponent UUID remap
        {
            const auto& codecs = Kite::ComponentCodecRegistry::Get();
            Kite::Scene srcScene;
            Kite::Scene dstScene;

            auto targetSrc = srcScene.CreateEntity("PairedSrc");
            auto actorSrc = srcScene.CreateEntity("WarperSrc");
            auto& srcMW = actorSrc.AddComponent<Kite::MotionWarpTargetComponent>();
            srcMW.Enabled = true;
            Kite::MotionWarpTargetEntry e;
            e.Name = "StrikeTarget";
            e.TargetWorldPositionD = glm::dvec3(100000.125, -12.5, -250000.875);
            e.TargetWorldRotation = glm::normalize(glm::angleAxis(glm::radians(45.0f), glm::vec3(0.0f, 1.0f, 0.0f)));
            e.PairedTargetEntityUUID = targetSrc.GetUUID();
            e.PairedTargetBoneName = "ChestAnchor";
            e.LocalOffsetFromPaired = glm::vec3(0.25f, 0.0f, -1.5f);
            e.YawOffsetFromPairedRadians = 0.75f;
            e.WarpTranslation = true;
            e.WarpRotation = false;
            e.Active = true;
            srcMW.Targets.push_back(e);
            srcMW.LastStepWarped = true;
            srcMW.LastActiveWindowName = "TransientOnly";

            const auto reg = codecs.FindCodec("MotionWarpTargetComponent");
            ok &= Check(reg && reg->Codec, "MotionWarpTargetComponent reflected codec is registered");
            if (reg && reg->Codec) {
                Kite::ComponentPropertyTree tree;
                Kite::ComponentWriteContext wctx{ srcScene.GetRegistry(), static_cast<entt::entity>(actorSrc), nullptr, false };
                ok &= Check(reg->Codec->WritePropertyTree(wctx, tree), "MotionWarpTargetComponent WritePropertyTree succeeds");
                std::ostringstream oss;
                ok &= Check(reg->Codec->WriteYamlSection(wctx, tree, oss), "MotionWarpTargetComponent WriteYamlSection succeeds");

                std::vector<std::string> lines;
                std::istringstream iss(oss.str());
                std::string line;
                bool first = true;
                while (std::getline(iss, line)) {
                    if (first && line.find(':') != std::string::npos && line.find("      ") != 0) {
                        first = false;
                        continue;
                    }
                    first = false;
                    lines.push_back(line);
                }
                Kite::ComponentPropertyTree parsed;
                ok &= Check(reg->Codec->ReadYamlLines(lines, parsed), "MotionWarpTargetComponent ReadYamlLines succeeds");

                auto actorDst = dstScene.CreateEntity("WarperDst");
                Kite::ComponentReadContext rctx{ dstScene.GetRegistry(), static_cast<entt::entity>(actorDst), nullptr, false, nullptr };
                ok &= Check(reg->Codec->ReadPropertyTree(rctx, parsed), "MotionWarpTargetComponent ReadPropertyTree succeeds");

                ok &= Check(actorDst.HasComponent<Kite::MotionWarpTargetComponent>(), "MotionWarpTargetComponent deserialized");
                if (actorDst.HasComponent<Kite::MotionWarpTargetComponent>()) {
                    const auto& dstMW = actorDst.GetComponent<Kite::MotionWarpTargetComponent>();
                    ok &= Check(dstMW.Targets.size() == 1 &&
                                dstMW.Targets[0].Name == "StrikeTarget" &&
                                std::abs(dstMW.Targets[0].TargetWorldPositionD.x - 100000.125) < 1e-9 &&
                                std::abs(dstMW.Targets[0].TargetWorldPositionD.z - (-250000.875)) < 1e-9 &&
                                dstMW.Targets[0].PairedTargetBoneName == "ChestAnchor" &&
                                dstMW.Targets[0].WarpRotation == false &&
                                !dstMW.LastStepWarped,
                                "MotionWarpTargetComponent YAML LWC double round-trip lossless and clears transient flags");
                }

                // CopyComponent UUID remapping via PostCopyFn
                auto targetCopy = dstScene.CreateEntity("PairedCopy");
                auto actorCopy = dstScene.CreateEntity("WarperCopy");
                std::unordered_map<Kite::UUID, entt::entity> uuidMap;
                uuidMap[targetSrc.GetUUID()] = static_cast<entt::entity>(targetCopy);
                Kite::ComponentCopyContext cctx{
                    dstScene.GetRegistry(), static_cast<entt::entity>(actorCopy),
                    srcScene.GetRegistry(), static_cast<entt::entity>(actorSrc),
                    uuidMap
                };
                reg->Codec->CopyComponent(cctx);
                ok &= Check(actorCopy.HasComponent<Kite::MotionWarpTargetComponent>() &&
                            actorCopy.GetComponent<Kite::MotionWarpTargetComponent>().Targets.size() == 1 &&
                            actorCopy.GetComponent<Kite::MotionWarpTargetComponent>().Targets[0].PairedTargetEntityUUID == targetCopy.GetUUID() &&
                            !actorCopy.GetComponent<Kite::MotionWarpTargetComponent>().LastStepWarped,
                            "MotionWarpTargetComponent CopyComponent remaps PairedTargetEntityUUID and resets transients");
            }
        }

        if (physInitHere && Kite::PhysicsEngine::IsInitialized()) Kite::PhysicsEngine::Shutdown();
        if (jobInitHere && Kite::JobSystem::IsInitialized()) Kite::JobSystem::Shutdown();
        return ok;
    }

    bool TestAssetCodecAndKTDCRoundTrip() {
        std::cout << "[Test] M55-B1.2 AnimationAssetCodec & KTDC QCLP Round-Trip...\n";
        bool ok = true;
        auto rig = BuildWarpRig();

        // 1. AnimationClipDefinition codec + QuantizedAnimationClip KTDC round-trip with MotionWarpWindows
        {
            Kite::AnimationClipDefinition clipDef;
            clipDef.Id = Kite::GenerateAnimationId();
            clipDef.Name = "VaultClip";
            clipDef.Duration = 1.2f;
            clipDef.FrameRate = 30.0f;
            clipDef.CompatibilitySignature = Kite::SkeletonDefinition::ComputeSignature(rig->GetBones());
            Kite::AnimationChannel ch;
            ch.BoneName = "Root";
            ch.Positions = { { 0.0f, glm::vec3(0.0f) }, { 1.2f, glm::vec3(0.0f, 1.0f, 2.0f) } };
            ch.Rotations = { { 0.0f, glm::quat(1, 0, 0, 0) }, { 1.2f, glm::quat(1, 0, 0, 0) } };
            ch.Scales = { { 0.0f, glm::vec3(1.0f) }, { 1.2f, glm::vec3(1.0f) } };
            clipDef.Channels.push_back(ch);

            Kite::MotionWarpWindowDefinition win;
            win.Id = "mw_vault";
            win.WindowName = "VaultLedge";
            win.WarpTargetName = "Ledge";
            win.StartTime = 0.15f;
            win.EndTime = 0.85f;
            win.WarpTranslation = true;
            win.WarpRotation = false;
            win.WarpVertical = true;
            win.MaxTranslationSpeed = 12.5f;
            win.MaxYawRateRadians = 4.0f;
            win.WarpWeight = 0.75f;
            clipDef.MotionWarpWindows.push_back(win);

            Kite::AssetDocument doc;
            ok &= Check(Kite::AnimationAssetCodec::EncodeAnimationClip(clipDef, doc), "EncodeAnimationClip succeeds");
            Kite::AnimationClipDefinition decodedDef;
            std::string err;
            ok &= Check(Kite::AnimationAssetCodec::DecodeAnimationClip(doc, decodedDef, &err), "DecodeAnimationClip succeeds");
            ok &= Check(decodedDef.MotionWarpWindows.size() == 1 &&
                        decodedDef.MotionWarpWindows[0].WindowName == "VaultLedge" &&
                        decodedDef.MotionWarpWindows[0].WarpTargetName == "Ledge" &&
                        decodedDef.MotionWarpWindows[0].WarpVertical == true &&
                        decodedDef.MotionWarpWindows[0].WarpRotation == false &&
                        std::abs(decodedDef.MotionWarpWindows[0].MaxTranslationSpeed - 12.5f) < 1e-4f &&
                        std::abs(decodedDef.MotionWarpWindows[0].WarpWeight - 0.75f) < 1e-4f,
                        "AnimationAssetCodec preserves MotionWarpWindowDefinition fields losslessly");

            // KTDC QCLP binary round-trip with warp windows
            Kite::AnimationClip srcClip(clipDef.Name, clipDef.Duration, clipDef.FrameRate);
            srcClip.AddChannel(ch);
            srcClip.SetMotionWarpWindows(clipDef.MotionWarpWindows);

            Kite::QuantizedAnimationClip qClip;
            ok &= Check(Kite::QuantizedAnimationClip::CompressFromClip(srcClip, clipDef.CompatibilitySignature, qClip),
                        "QuantizedAnimationClip::CompressFromClip succeeds with MotionWarpWindows");
            Kite::SHA256Digest key{};
            key.Bytes.fill(0x42);
            std::vector<uint8_t> ktdcBytes;
            ok &= Check(qClip.SerializeToKTDC(key, ktdcBytes, &err), "SerializeToKTDC succeeds with MotionWarpWindows");
            std::shared_ptr<Kite::QuantizedAnimationClip> qDecoded;
            ok &= Check(Kite::QuantizedAnimationClip::DeserializeFromKTDC(ktdcBytes, qDecoded, &err) && qDecoded != nullptr,
                        "DeserializeFromKTDC succeeds with MotionWarpWindows");
            if (qDecoded) {
                ok &= Check(qDecoded->GetMotionWarpWindows().size() == 1 &&
                            qDecoded->GetMotionWarpWindows()[0].WindowName == "VaultLedge" &&
                            qDecoded->GetMotionWarpWindows()[0].WarpVertical == true,
                            "KTDC QCLP round-trip preserves MotionWarpWindows");
            }

            // KTDC QCLP backward-compatibility with empty windows
            Kite::AnimationClip emptyWinClip("Plain", 1.2f, 30.0f);
            emptyWinClip.AddChannel(ch);
            Kite::QuantizedAnimationClip qEmpty;
            ok &= Check(Kite::QuantizedAnimationClip::CompressFromClip(emptyWinClip, clipDef.CompatibilitySignature, qEmpty),
                        "CompressFromClip succeeds with empty MotionWarpWindows");
            std::vector<uint8_t> emptyKtdc;
            std::shared_ptr<Kite::QuantizedAnimationClip> qEmptyDecoded;
            ok &= Check(qEmpty.SerializeToKTDC(key, emptyKtdc, &err) &&
                        Kite::QuantizedAnimationClip::DeserializeFromKTDC(emptyKtdc, qEmptyDecoded, &err) &&
                        qEmptyDecoded && qEmptyDecoded->GetMotionWarpWindows().empty() &&
                        qEmptyDecoded->GetPoseSearchWindows().empty(),
                        "KTDC QCLP empty MotionWarpWindows/PoseSearchWindows round-trip");

            // KTDC QCLP v2 round-trip preserving PoseSearchWindows even when MotionWarpWindows is empty
            Kite::AnimationClip pswClip("PSWClip", 1.2f, 30.0f);
            pswClip.AddChannel(ch);
            pswClip.SetPoseSearchWindows({
                { "psw-block", Kite::PoseSearchWindowKind::BlockTransition, 0.2f, 0.6f, 0.0f, "" },
                { "psw-branch", Kite::PoseSearchWindowKind::BranchIn, 0.0f, 0.18f, -0.8f, "" },
                { "psw-cost", Kite::PoseSearchWindowKind::ModifyCost, 0.65f, 1.2f, 12.0f, "" },
                { "psw-event", Kite::PoseSearchWindowKind::Event, 0.1f, 0.5f, -0.5f, "PivotTurn" }
            });
            Kite::QuantizedAnimationClip qPsw;
            ok &= Check(Kite::QuantizedAnimationClip::CompressFromClip(pswClip, clipDef.CompatibilitySignature, qPsw),
                        "CompressFromClip succeeds with PoseSearchWindows");
            std::vector<uint8_t> pswKtdc;
            std::shared_ptr<Kite::QuantizedAnimationClip> qPswDecoded;
            ok &= Check(qPsw.SerializeToKTDC(key, pswKtdc, &err) &&
                        Kite::QuantizedAnimationClip::DeserializeFromKTDC(pswKtdc, qPswDecoded, &err) &&
                        qPswDecoded != nullptr,
                        "KTDC QCLP v2 DeserializeFromKTDC succeeds with PoseSearchWindows");
            if (qPswDecoded) {
                Kite::AnimationClip attachedClip;
                attachedClip.AttachQuantizedBacking(qPswDecoded);
                const auto& wins = attachedClip.GetPoseSearchWindows();
                ok &= Check(wins.size() == 4u &&
                            wins[0].Kind == Kite::PoseSearchWindowKind::BlockTransition &&
                            wins[1].Kind == Kite::PoseSearchWindowKind::BranchIn &&
                            std::abs(wins[1].CostBias - (-0.8f)) < 1e-4f &&
                            wins[2].Kind == Kite::PoseSearchWindowKind::ModifyCost &&
                            std::abs(wins[2].CostBias - 12.0f) < 1e-4f &&
                            wins[3].Kind == Kite::PoseSearchWindowKind::Event &&
                            wins[3].Tag == "PivotTurn",
                            "AttachQuantizedBacking preserves all 4 PoseSearchWindow kinds and fields");
            }
        }

        // 2. AnimatorControllerDefinition SyncGroupName & SyncRole codec round-trip
        {
            Kite::AnimatorControllerDefinition ctrlDef;
            ctrlDef.Id = Kite::GenerateAnimationId();
            ctrlDef.Name = "SyncCodecCtrl";
            ctrlDef.CompatibilitySignature = Kite::SkeletonDefinition::ComputeSignature(rig->GetBones());

            Kite::ParameterDefinition p;
            p.Id = "p_speed";
            p.Name = "Speed";
            p.Type = Kite::AnimatorParameterType::Float;
            p.Default = 0.0f;
            ctrlDef.Parameters.push_back(p);

            Kite::StateDefinition st;
            st.Id = "st_loco";
            st.Name = "Loco";
            st.NodeType = Kite::AnimationNodeType::BlendSpace1D;
            st.BlendParameterX = "Speed";
            st.SyncGroupName = "Gait";
            st.SyncRole = Kite::SyncGroupRole::Leader;

            Kite::BlendClipDefinition bp;
            bp.Id = "bp_0";
            bp.Value = 0.0f;
            bp.ClipRef = "clip://walk";
            bp.SyncRole = Kite::SyncGroupRole::Follower;
            st.BlendPoints.push_back(bp);

            ctrlDef.EntryStateId = st.Id;
            ctrlDef.States.push_back(st);

            Kite::AssetDocument doc;
            ok &= Check(Kite::AnimationAssetCodec::EncodeAnimatorController(ctrlDef, doc), "EncodeAnimatorController succeeds");
            Kite::AnimatorControllerDefinition decoded;
            std::string err;
            ok &= Check(Kite::AnimationAssetCodec::DecodeAnimatorController(doc, decoded, &err), "DecodeAnimatorController succeeds");
            ok &= Check(decoded.States.size() == 1 &&
                        decoded.States[0].SyncGroupName == "Gait" &&
                        decoded.States[0].SyncRole == Kite::SyncGroupRole::Leader &&
                        decoded.States[0].BlendPoints.size() == 1 &&
                        decoded.States[0].BlendPoints[0].SyncRole == Kite::SyncGroupRole::Follower,
                        "AnimationAssetCodec preserves State and BlendPoint SyncGroup metadata");
        }
        return ok;
    }

} // namespace

int main() {
    std::cout << std::unitbuf;
    bool ok = true;
    ok &= TestSyncGroupRolesAndFallback();
    ok &= TestCrossStateTransitionSyncMarkerAlignment();
    ok &= TestMotionWarpSolverMultiStepLWCAndClamps();
    ok &= TestSceneMotionWarpComponentPairedSyncAndCodec();
    ok &= TestAssetCodecAndKTDCRoundTrip();

    if (ok) {
        std::cout << "KiteM55SyncAndMotionWarpTests: ALL PASSED\n";
        return 0;
    }
    std::cerr << "KiteM55SyncAndMotionWarpTests: FAILED\n";
    return 1;
}
