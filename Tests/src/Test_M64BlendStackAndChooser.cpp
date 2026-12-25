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

#include <Kite/AnimationAssetCodec.hpp>
#include <Kite/AnimationClip.hpp>
#include <Kite/AnimationDefinition.hpp>
#include <Kite/AnimationResources.hpp>
#include <Kite/ChooserTable.hpp>
#include <Kite/CompiledControllerProgram.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/LocomotionWarping.hpp>
#include <Kite/OffsetRootBone.hpp>
#include <Kite/MotionMatchBlendStack.hpp>
#include <Kite/MotionMatchReplication.hpp>
#include <Kite/PoseSearchDatabase.hpp>
#include <Kite/PoseSearchSchema.hpp>
#include <Kite/ProjectCooker.hpp>
#include <Kite/ProjectSerializer.hpp>
#include <Kite/Skeleton.hpp>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <new>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

    thread_local bool g_CountHeapAllocs = false;
    thread_local size_t g_HeapAllocCount = 0u;

} // namespace

void* operator new(std::size_t size) {
    if (g_CountHeapAllocs) {
        ++g_HeapAllocCount;
    }
    if (void* p = std::malloc(size ? size : 1u)) {
        return p;
    }
    throw std::bad_alloc();
}

void operator delete(void* ptr) noexcept {
    std::free(ptr);
}

void operator delete(void* ptr, std::size_t) noexcept {
    std::free(ptr);
}

namespace {

    bool Check(bool cond, const char* msg) {
        if (!cond) {
            std::cerr << "FAIL: " << msg << "\n";
            return false;
        }
        return true;
    }

    struct ScopedTempDir {
        std::filesystem::path Root;
        explicit ScopedTempDir(const char* prefix) {
            const auto base = std::filesystem::temp_directory_path() / "KiteEngineM64BTests";
            std::error_code ec;
            std::filesystem::create_directories(base, ec);
            const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
            Root = base / (std::string(prefix) + "_" + std::to_string(stamp));
            std::filesystem::create_directories(Root, ec);
        }
        ~ScopedTempDir() {
            std::error_code ec;
            std::filesystem::remove_all(Root, ec);
        }
    };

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

    Kite::SkeletonDefinition MakeRigDef() {
        std::vector<Kite::Bone> bones = {
            MakeBone("root", -1, glm::vec3(0.0f)),
            MakeBone("pelvis", 0, glm::vec3(0.0f, 0.95f, 0.0f)),
            MakeBone("thigh_l", 1, glm::vec3(-0.12f, -0.05f, 0.0f)),
            MakeBone("foot_l", 2, glm::vec3(0.0f, -0.84f, 0.0f)),
            MakeBone("thigh_r", 1, glm::vec3(0.12f, -0.05f, 0.0f)),
            MakeBone("foot_r", 4, glm::vec3(0.0f, -0.84f, 0.0f))
        };
        std::vector<glm::mat4> globals(bones.size(), glm::mat4(1.0f));
        for (size_t i = 0; i < bones.size(); ++i) {
            const int p = bones[i].ParentID;
            globals[i] = (p >= 0) ? (globals[static_cast<size_t>(p)] * bones[i].LocalTransform) : bones[i].LocalTransform;
            bones[i].InverseBindMatrix = glm::inverse(globals[i]);
        }
        Kite::SkeletonDefinition def;
        def.SchemaVersion = 1u;
        def.Id = Kite::GenerateAnimationId();
        def.Name = "M64BRig";
        def.Bones = std::move(bones);
        def.CompatibilitySignature = Kite::SkeletonDefinition::ComputeSignature(def.Bones);
        return def;
    }

    std::shared_ptr<Kite::AnimationClip> MakeDirectionalClip(
        const std::string& name,
        const Kite::Skeleton& rig,
        const glm::vec3& velXZ,
        float thighAngle,
        float duration = 1.2f,
        float fps = 30.0f) {
        auto clip = std::make_shared<Kite::AnimationClip>(name, duration, fps);
        Kite::RootMotionConfig rm;
        rm.Mode = Kite::RootMotionMode::RootBone;
        rm.ExtractTranslationX = true;
        rm.ExtractTranslationZ = true;
        rm.ExtractYaw = true;
        clip->SetRootMotion(rm);

        Kite::AnimationChannel rootCh, thighL, thighR;
        rootCh.BoneName = "root"; rootCh.BoneIndex = 0;
        thighL.BoneName = "thigh_l"; thighL.BoneIndex = 2;
        thighR.BoneName = "thigh_r"; thighR.BoneIndex = 4;

        const uint32_t frames = static_cast<uint32_t>(std::round(duration * fps)) + 1u;
        for (uint32_t i = 0; i < frames; ++i) {
            const float t = std::min(duration, static_cast<float>(i) / fps);
            const float phase = (duration > 1e-4f) ? (t / duration) : 0.0f;
            const float swing = std::sin(phase * 6.2831853f) * thighAngle;
            rootCh.Positions.push_back({ t, velXZ * t });
            rootCh.Rotations.push_back({ t, glm::quat(1.0f, 0.0f, 0.0f, 0.0f) });
            thighL.Rotations.push_back({ t, glm::angleAxis(swing, glm::vec3(1.0f, 0.0f, 0.0f)) });
            thighR.Rotations.push_back({ t, glm::angleAxis(-swing, glm::vec3(1.0f, 0.0f, 0.0f)) });
        }
        std::vector<Kite::AnimationChannel> chs;
        chs.push_back(std::move(rootCh));
        chs.push_back(std::move(thighL));
        chs.push_back(std::move(thighR));
        std::vector<std::string> errs;
        clip->ReplaceChannels(std::move(chs), &rig, &errs);
        return clip;
    }

    Kite::PoseSearchQuery MakeDirQuery(const glm::vec2& velXZ) {
        Kite::PoseSearchQuery q{};
        q.UsePoseFeatures = false;
        const float len = glm::length(velXZ);
        const glm::vec2 fwd = (len > 1e-4f) ? (velXZ / len) : glm::vec2(0.0f, 1.0f);
        for (size_t h = 0; h < 3; ++h) {
            q.TrajectoryPosXZ[h] = velXZ * Kite::kPoseTrajectoryHorizons[h];
            q.TrajectoryFacingXZ[h] = fwd;
        }
        q.HasPastTrajectory = true;
        q.PastTrajectoryCount = 2u;
        q.PastTrajectoryOffsets[0] = -0.4f;
        q.PastTrajectoryOffsets[1] = -0.2f;
        q.PastTrajectoryPosXZ[0] = velXZ * -0.4f;
        q.PastTrajectoryPosXZ[1] = velXZ * -0.2f;
        q.PastTrajectoryFacingXZ[0] = fwd;
        q.PastTrajectoryFacingXZ[1] = fwd;

        q.FutureTrajectoryCount = 3u;
        q.FutureTrajectoryOffsets[0] = 0.2f;
        q.FutureTrajectoryOffsets[1] = 0.4f;
        q.FutureTrajectoryOffsets[2] = 0.8f;
        q.FutureTrajectoryPosXZ[0] = velXZ * 0.2f;
        q.FutureTrajectoryPosXZ[1] = velXZ * 0.4f;
        q.FutureTrajectoryPosXZ[2] = velXZ * 0.8f;
        q.FutureTrajectoryFacingXZ[0] = fwd;
        q.FutureTrajectoryFacingXZ[1] = fwd;
        q.FutureTrajectoryFacingXZ[2] = fwd;
        return q;
    }

    bool PoseIsFinite(const Kite::AnimationPose& p) {
        for (const auto& t : p.Transforms) {
            if (!std::isfinite(t.Translation.x) || !std::isfinite(t.Translation.y) || !std::isfinite(t.Translation.z) ||
                !std::isfinite(t.Rotation.w) || !std::isfinite(t.Rotation.x) || !std::isfinite(t.Rotation.y) || !std::isfinite(t.Rotation.z) ||
                !std::isfinite(t.Scale.x) || !std::isfinite(t.Scale.y) || !std::isfinite(t.Scale.z)) {
                return false;
            }
        }
        return true;
    }

    bool TestBlendStackContinuityAndOverflow() {
        std::cout << "[M64-B1.2] Running TestBlendStackContinuityAndOverflow...\n";
        bool ok = true;

        // Pure stack math: both SmoothStep and Quintic keep normalized weights == 1.0.
        for (auto mode : { Kite::BlendStackCurveMode::SmoothStep, Kite::BlendStackCurveMode::Quintic }) {
            Kite::MotionMatchBlendStack stack;
            stack.Configure(4u, mode);
            bool ov = false;
            stack.PushLayer(0, 0, 0.0, 0.2f, true, false, 1u, ov);
            ok &= Check(!ov && stack.GetActiveLayerCount() == 1u, "First push has no overflow");
            stack.PushLayer(1, 1, 0.1, 0.2f, true, false, 1u, ov);
            stack.PushLayer(2, 2, 0.2, 0.2f, true, false, 1u, ov);
            stack.PushLayer(3, 3, 0.3, 0.2f, true, false, 1u, ov);
            ok &= Check(!ov && stack.GetActiveLayerCount() == 4u, "Four pushes fill stack capacity cleanly");
            stack.Step(0.05f, 1.0f, nullptr, nullptr);
            float wSum = 0.0f;
            for (uint32_t i = 0; i < stack.GetActiveLayerCount(); ++i) {
                wSum += stack.GetLayer(i).Weight;
            }
            ok &= Check(std::abs(wSum - 1.0f) < 1e-4f, "BlendStack weights strictly sum to 1.0");
            stack.PushLayer(4, 4, 0.0, 0.2f, true, false, 1u, ov);
            ok &= Check(ov && stack.GetOverflowCount() == 1u && stack.GetActiveLayerCount() == 4u,
                        "Fifth push signals overflow and increments OverflowCount");
        }

        // Runtime AnimatorInstanceState multi-clip continuity & overflow PoseInertializer fallback.
        const auto rigDef = MakeRigDef();
        auto rig = Kite::BuildAnimationSkeleton(rigDef);
        auto cFwd   = MakeDirectionalClip("Fwd", *rig, glm::vec3(0, 0, 3), 0.7f);
        auto cBack  = MakeDirectionalClip("Back", *rig, glm::vec3(0, 0, -3), 0.7f);
        auto cLeft  = MakeDirectionalClip("Left", *rig, glm::vec3(-3, 0, 0), 0.7f);
        auto cRight = MakeDirectionalClip("Right", *rig, glm::vec3(3, 0, 0), 0.7f);

        auto schema = Kite::PoseSearchSchemaDefinition::CreateDefaultPastFutureSchema("pelvis", "foot_l", "foot_r");
        Kite::PoseSearchDatabaseDefinition dbDef;
        dbDef.Id = Kite::GenerateAnimationId();
        dbDef.Name = "DirDB";
        dbDef.SkeletonRef = "Rig.kiteasset";
        dbDef.CompatibilitySignature = rigDef.CompatibilitySignature;
        dbDef.SampleRate = 30.0f;
        dbDef.InertializeDuration = 0.25f;
        dbDef.ClipRefs = { "Fwd.kiteasset", "Back.kiteasset", "Left.kiteasset", "Right.kiteasset" };

        std::shared_ptr<Kite::PoseSearchDatabase> db;
        std::string err;
        ok &= Check(Kite::PoseSearchDatabase::BuildFromClipsWithSchema(
                        dbDef, schema, *rig, { cFwd, cBack, cLeft, cRight }, db, &err) && db,
                    ("Build DirDB succeeds: " + err).c_str());
        if (!db) return false;

        Kite::AnimatorControllerDefinition ctrlDef;
        ctrlDef.SchemaVersion = 1u;
        ctrlDef.Id = Kite::GenerateAnimationId();
        ctrlDef.Name = "BlendStackCtrl";
        ctrlDef.CompatibilitySignature = rigDef.CompatibilitySignature;
        Kite::StateDefinition st;
        st.Id = "st-mm"; st.Name = "LocoMM";
        st.NodeType = Kite::AnimationNodeType::MotionMatching;
        st.MotionAssetRef = "DirDB.kiteasset";
        st.Loop = true;
        ctrlDef.States.push_back(st);
        ctrlDef.EntryStateId = st.Id;

        Kite::ControllerCompileExtras extras;
        extras.PoseSearchDatabases["DirDB.kiteasset"] = db;
        std::unordered_map<std::string, std::shared_ptr<const Kite::AnimationClip>> clips{
            { "Fwd.kiteasset", cFwd }, { "Back.kiteasset", cBack },
            { "Left.kiteasset", cLeft }, { "Right.kiteasset", cRight }
        };
        auto prog = Kite::CompiledControllerProgram::Compile(ctrlDef, rig, clips, &err, &extras);
        ok &= Check(prog != nullptr, ("Compile BlendStack controller: " + err).c_str());
        if (!prog) return false;

        Kite::AnimatorInstanceState inst;
        inst.Initialize(prog);
        inst.ConfigureMotionMatchBlendStack(4u, Kite::BlendStackCurveMode::Quintic);
        inst.SetMotionMatchInterruptMode(Kite::MotionMatchInterruptMode::ForceInterrupt);

        const std::array<glm::vec2, 5> dirs = {
            glm::vec2(0, 3), glm::vec2(0, -3), glm::vec2(-3, 0), glm::vec2(3, 0), glm::vec2(0, 3)
        };
        bool sawMultiLayer = false;
        bool sawOverflowInertialize = false;
        float maxRotStepRad = 0.0f;
        Kite::AnimationPose prevPose(rig->GetBoneCount());
        bool hasPrev = false;

        for (size_t d = 0; d < dirs.size(); ++d) {
            inst.SetMotionMatchQuery(MakeDirQuery(dirs[d]));
            inst.StepFixed(1.0f / 60.0f);
            ok &= Check(PoseIsFinite(inst.GetCurrentPose()), "BlendStack pose stays finite");
            if (inst.GetMotionMatchBlendStack().GetActiveLayerCount() >= 2u) sawMultiLayer = true;
            if (inst.GetMotionMatchBlendStack().GetOverflowCount() > 0u && inst.IsInertializing()) {
                sawOverflowInertialize = true;
            }
            if (hasPrev) {
                for (size_t b = 2; b < rig->GetBoneCount(); ++b) {
                    const float dotAbs = std::clamp(std::abs(glm::dot(
                        glm::normalize(prevPose.Transforms[b].Rotation),
                        glm::normalize(inst.GetCurrentPose().Transforms[b].Rotation))), 0.0f, 1.0f);
                    maxRotStepRad = std::max(maxRotStepRad, 2.0f * std::acos(dotAbs));
                }
            }
            prevPose = inst.GetCurrentPose();
            hasPrev = true;
        }
        ok &= Check(sawMultiLayer, "Rapid reversals create >= 2 concurrent BlendStack layers");
        ok &= Check(sawOverflowInertialize, "BlendStack overflow activates PoseInertializer fallback");
        ok &= Check(maxRotStepRad < 0.6f, "Joint rotation delta remains bounded during rapid reversals");
        return ok;
    }

    bool TestInterruptModesAndCostBreakdown() {
        std::cout << "[M64-B1.2] Running TestInterruptModesAndCostBreakdown...\n";
        bool ok = true;

        const auto rigDef = MakeRigDef();
        auto rig = Kite::BuildAnimationSkeleton(rigDef);
        auto cFwd  = MakeDirectionalClip("Fwd", *rig, glm::vec3(0, 0, 3), 0.5f, 1.5f);
        // BlockTransition covers entire [0.0, 1.2] window of Fwd clip.
        cFwd->SetPoseSearchWindows({
            { "w-lock", Kite::PoseSearchWindowKind::BlockTransition, 0.0f, 1.2f, 0.0f, "Locked" }
        });
        auto cBack = MakeDirectionalClip("Back", *rig, glm::vec3(0, 0, -3), 0.5f, 1.5f);

        auto schema = Kite::PoseSearchSchemaDefinition::CreateDefaultPastFutureSchema("pelvis", "foot_l", "foot_r");
        Kite::PoseSearchDatabaseDefinition dbDefA;
        dbDefA.Id = Kite::GenerateAnimationId();
        dbDefA.Name = "DBA";
        dbDefA.SkeletonRef = "Rig.kiteasset";
        dbDefA.CompatibilitySignature = rigDef.CompatibilitySignature;
        dbDefA.ClipRefs = { "Fwd.kiteasset", "Back.kiteasset" };

        Kite::PoseSearchDatabaseDefinition dbDefB = dbDefA;
        dbDefB.Id = Kite::GenerateAnimationId();
        dbDefB.Name = "DBB";
        dbDefB.ClipRefs = { "Back.kiteasset" };

        std::shared_ptr<Kite::PoseSearchDatabase> dbA, dbB;
        std::string err;
        ok &= Check(Kite::PoseSearchDatabase::BuildFromClipsWithSchema(dbDefA, schema, *rig, { cFwd, cBack }, dbA, &err) && dbA,
                    ("Build DBA: " + err).c_str());
        ok &= Check(Kite::PoseSearchDatabase::BuildFromClipsWithSchema(dbDefB, schema, *rig, { cBack }, dbB, &err) && dbB,
                    ("Build DBB: " + err).c_str());
        if (!dbA || !dbB) return false;

        // Verify PoseSearchCostBreakdown channel math.
        Kite::PoseSearchCostBreakdown bd{};
        const auto qRes = dbA->Query(MakeDirQuery(glm::vec2(0, -3)), 0u, 0.2f, &bd);
        ok &= Check(qRes.Valid && bd.Valid, "Query fills PoseSearchCostBreakdown");
        const float sumChannels = bd.PastTrajectoryCost + bd.FutureTrajectoryCost + bd.PoseCost +
                                  bd.VelocityCost + bd.ContinuingBias + bd.WindowBias;
        ok &= Check(std::abs(sumChannels - bd.TotalCost) < 1e-4f,
                    "PoseSearchCostBreakdown components sum strictly to TotalCost");

        Kite::AnimatorControllerDefinition ctrlDef;
        ctrlDef.SchemaVersion = 1u;
        ctrlDef.Id = Kite::GenerateAnimationId();
        ctrlDef.Name = "InterruptCtrl";
        ctrlDef.CompatibilitySignature = rigDef.CompatibilitySignature;
        Kite::StateDefinition st;
        st.Id = "st-mm"; st.Name = "LocoMM";
        st.NodeType = Kite::AnimationNodeType::MotionMatching;
        st.MotionAssetRef = "DBA.kiteasset";
        st.Loop = true;
        ctrlDef.States.push_back(st);
        ctrlDef.EntryStateId = st.Id;

        Kite::ControllerCompileExtras extras;
        extras.PoseSearchDatabases["DBA.kiteasset"] = dbA;
        std::unordered_map<std::string, std::shared_ptr<const Kite::AnimationClip>> clips{
            { "Fwd.kiteasset", cFwd }, { "Back.kiteasset", cBack }
        };
        auto prog = Kite::CompiledControllerProgram::Compile(ctrlDef, rig, clips, &err, &extras);
        ok &= Check(prog != nullptr, "Compile InterruptCtrl");
        if (!prog) return false;

        Kite::AnimatorInstanceState inst;
        inst.Initialize(prog);
        inst.SetMotionMatchInterruptMode(Kite::MotionMatchInterruptMode::NeverInterruptDuringBlockWindow);
        inst.SetMotionMatchQuery(MakeDirQuery(glm::vec2(0, 3)));
        inst.StepFixed(0.05f);
        ok &= Check(inst.GetMotionMatchActiveClipIndex() == 0, "Initial match selects Fwd (clip 0)");

        // Request Back while inside BlockTransition -> must stay on clip 0 and report BlockedByWindow.
        inst.SetMotionMatchQuery(MakeDirQuery(glm::vec2(0, -3)));
        inst.StepFixed(0.2f);
        ok &= Check(inst.GetMotionMatchActiveClipIndex() == 0 &&
                        inst.GetLastMotionMatchCostBreakdown().BlockedByWindow,
                    "NeverInterruptDuringBlockWindow blocks switch inside BlockTransition");

        // ForceInterrupt bypasses BlockTransition immediately.
        inst.SetMotionMatchInterruptMode(Kite::MotionMatchInterruptMode::ForceInterrupt);
        inst.StepFixed(0.016f);
        ok &= Check(inst.GetMotionMatchActiveClipIndex() == 1,
                    "ForceInterrupt bypasses BlockTransition window");

        // InterruptOnDatabaseChange switches cleanly and reports DatabaseChanged.
        inst.SetMotionMatchInterruptMode(Kite::MotionMatchInterruptMode::InterruptOnDatabaseChange);
        inst.SetActivePoseSearchDatabase(dbB);
        inst.StepFixed(0.016f);
        ok &= Check(inst.GetLastMotionMatchCostBreakdown().DatabaseChanged &&
                        inst.GetMotionMatchActiveClipIndex() == 0,
                    "SetActivePoseSearchDatabase triggers immediate search with DatabaseChanged=true");

        // InterruptOnDatabaseChange MUST also block intra-DB switch during BlockTransition window.
        inst.SetActivePoseSearchDatabase(dbA);
        inst.SetMotionMatchQuery(MakeDirQuery(glm::vec2(0, 3)));
        inst.StepFixed(0.016f);
        ok &= Check(inst.GetMotionMatchActiveClipIndex() == 0,
                    "Switching back to DBA picks Fwd (clip 0)");
        inst.SetMotionMatchQuery(MakeDirQuery(glm::vec2(0, -3)));
        inst.StepFixed(0.2f);
        ok &= Check(inst.GetMotionMatchActiveClipIndex() == 0 &&
                        inst.GetLastMotionMatchCostBreakdown().BlockedByWindow,
                    "InterruptOnDatabaseChange blocks intra-DB switch inside BlockTransition");

        // Continuing pose hysteresis & mirrored-flag awareness.
        auto mirDef = Kite::MirrorDataTable::AutoGeneratePairs(*rig, Kite::MirrorAxis::X, "MirTest");
        auto mirTable = Kite::MirrorDataTable::Compile(mirDef, *rig, &err);
        Kite::PoseSearchDatabaseDefinition dbMirDef = dbDefA;
        dbMirDef.Id = Kite::GenerateAnimationId();
        dbMirDef.Name = "DBMir";
        dbMirDef.ContinuingPoseBias = -1.0f;
        dbMirDef.ClipMetadata = {
            { 0.0f, Kite::PoseSearchMirrorPolicy::Both, Kite::PoseSearchLoopOverride::Auto, {} },
            { 0.0f, Kite::PoseSearchMirrorPolicy::OriginalOnly, Kite::PoseSearchLoopOverride::Auto, {} }
        };
        auto cFwdUnblocked = MakeDirectionalClip("FwdUnblocked", *rig, glm::vec3(0, 0, 3), 0.5f, 1.5f);
        std::shared_ptr<Kite::PoseSearchDatabase> dbMir;
        ok &= Check(Kite::PoseSearchDatabase::BuildFromClipsWithSchema(
                        dbMirDef, schema, *rig, { cFwdUnblocked, cBack }, dbMir, &err, mirTable.get()) && dbMir,
                    ("Build DBMir: " + err).c_str());
        if (dbMir) {
            float rawOrig = -1.0f, biasedOrig = -1.0f;
            float rawMir = -1.0f, biasedMir = -1.0f;
            const auto qFwd = MakeDirQuery(glm::vec2(0, 3));
            const bool foundOrig = dbMir->EvaluateContinuingPoseCost(qFwd, 0u, 0.2f, false, rawOrig, biasedOrig);
            const bool foundMir = dbMir->EvaluateContinuingPoseCost(qFwd, 0u, 0.2f, true, rawMir, biasedMir);
            ok &= Check(foundOrig && foundMir &&
                            std::abs((biasedOrig - rawOrig) - dbMir->GetContinuingPoseBias()) < 1e-4f,
                        "EvaluateContinuingPoseCost distinguishes mirrored vs unmirrored continuing pose");
            Kite::PoseSearchCostBreakdown bdOrig{}, bdMir{};
            const auto resOrig = dbMir->Query(qFwd, 0u, 0.2f, &bdOrig, false);
            const auto resMir = dbMir->Query(qFwd, 0u, 0.2f, &bdMir, true);
            ok &= Check(resOrig.Valid && resMir.Valid &&
                            std::abs(bdOrig.ContinuingBias - (-1.0f)) < 1e-4f &&
                            bdMir.Mirrored,
                        "Query applies continuing bias according to currentMirrored flag");
        }
        return ok;
    }

    bool TestChooserTableAllColumnsNestedZeroAllocAndKTDC() {
        std::cout << "[M64-B1.2] Running TestChooserTableAllColumnsNestedZeroAllocAndKTDC...\n";
        bool ok = true;
        ScopedTempDir tmp("Chooser");

        // Nested sub-chooser for Crouch vs Stand.
        Kite::ChooserTableDefinition subDef;
        subDef.Id = Kite::GenerateAnimationId();
        subDef.Name = "SubLoco";
        subDef.Columns = { { "Crouching", Kite::ChooserColumnKind::Bool } };
        Kite::ChooserRowDefinition rCrouch;
        rCrouch.Name = "Crouch"; rCrouch.Priority = 10;
        rCrouch.ResultKind = Kite::ChooserResultKind::PoseSearchDatabase;
        rCrouch.ResultAssetRef = "DB_Crouch.kiteasset";
        Kite::ChooserCellPredicate cTrue; cTrue.Op = Kite::ChooserCellMatchOp::Equal; cTrue.BoolValue = true;
        rCrouch.Cells = { cTrue };
        subDef.Rows = { rCrouch };
        subDef.FallbackResultKind = Kite::ChooserResultKind::PoseSearchDatabase;
        subDef.FallbackAssetRef = "DB_Stand.kiteasset";

        std::string err;
        auto subTable = Kite::ChooserTable::Compile(subDef, &err);
        ok &= Check(subTable != nullptr, ("Compile SubLoco ChooserTable: " + err).c_str());

        // Main chooser exercising all 5 column kinds.
        Kite::ChooserTableDefinition mainDef;
        mainDef.Id = Kite::GenerateAnimationId();
        mainDef.Name = "MainChooser";
        mainDef.Columns = {
            { "Grounded", Kite::ChooserColumnKind::Bool },
            { "Stance", Kite::ChooserColumnKind::Int },
            { "Speed", Kite::ChooserColumnKind::FloatRange },
            { "Tags", Kite::ChooserColumnKind::GameplayTag },
            { "Target", Kite::ChooserColumnKind::ObjectValid }
        };

        Kite::ChooserRowDefinition rowVault;
        rowVault.Name = "Vault"; rowVault.Priority = 100;
        rowVault.ResultKind = Kite::ChooserResultKind::AnimationMontage;
        rowVault.ResultAssetRef = "M_Vault.kiteasset";
        Kite::ChooserCellPredicate pAny, pTrue, pInt1, pRange, pTag, pValid;
        pAny.Op = Kite::ChooserCellMatchOp::Any;
        pTrue.Op = Kite::ChooserCellMatchOp::Equal; pTrue.BoolValue = true;
        pInt1.Op = Kite::ChooserCellMatchOp::Equal; pInt1.IntValue = 1;
        pRange.Op = Kite::ChooserCellMatchOp::InRange; pRange.FloatMin = 2.0f; pRange.FloatMax = 8.0f;
        pTag.Op = Kite::ChooserCellMatchOp::HasTag; pTag.TagValue = "Traversal.Vault";
        pValid.Op = Kite::ChooserCellMatchOp::IsValid;
        rowVault.Cells = { pTrue, pInt1, pRange, pTag, pValid };

        Kite::ChooserRowDefinition rowNested;
        rowNested.Name = "GroundLoco"; rowNested.Priority = 50;
        rowNested.ResultKind = Kite::ChooserResultKind::ChooserTable;
        rowNested.ResultAssetRef = "SubLoco.kiteasset";
        rowNested.Cells = { pTrue, pAny, pAny, pAny, pAny };

        mainDef.Rows = { rowNested, rowVault }; // Out of priority order to verify sorting.
        mainDef.FallbackResultKind = Kite::ChooserResultKind::PoseSearchDatabase;
        mainDef.FallbackAssetRef = "DB_Air.kiteasset";

        const auto textPath = (tmp.Root / "MainChooser.kiteasset").string();
        ok &= Check(Kite::AnimationAssetCodec::SaveChooserTable(textPath, mainDef, &err),
                    ("SaveChooserTable text: " + err).c_str());
        Kite::ChooserTableDefinition loadedDef;
        ok &= Check(Kite::AnimationAssetCodec::LoadChooserTable(textPath, loadedDef, &err),
                    ("LoadChooserTable text: " + err).c_str());
        auto mainTable = Kite::ChooserTable::Compile(loadedDef, &err);
        ok &= Check(mainTable != nullptr, "Compile loaded MainChooser");

        // KTDC CHSR binary round-trip.
        std::vector<uint8_t> chsrBytes;
        ok &= Check(mainTable->SerializeToKTDC(Kite::SHA256Digest{}, chsrBytes, &err),
                    ("SerializeToKTDC CHSR: " + err).c_str());
        std::shared_ptr<Kite::ChooserTable> mainBin;
        ok &= Check(Kite::ChooserTable::DeserializeFromKTDC(chsrBytes, mainBin, &err) && mainBin,
                    ("DeserializeFromKTDC CHSR: " + err).c_str());
        if (!mainBin || !subTable) return false;

        auto resolver = [](const void* ud, std::string_view ref) -> const Kite::ChooserTable* {
            const auto* map = static_cast<const std::unordered_map<std::string, const Kite::ChooserTable*>*>(ud);
            auto it = map->find(std::string(ref));
            return (it != map->end()) ? it->second : nullptr;
        };
        std::unordered_map<std::string, const Kite::ChooserTable*> tables{
            { "SubLoco.kiteasset", subTable.get() }
        };

        Kite::ChooserEvalContext ctxVault;
        ctxVault.SetBool("Grounded", true);
        ctxVault.SetInt("Stance", 1);
        ctxVault.SetFloat("Speed", 4.5f);
        ctxVault.AddGameplayTag("Traversal.Vault");
        ctxVault.SetObjectValid("Target", true);
        Kite::ChooserEvalResult res{};
        ok &= Check(mainBin->Evaluate(ctxVault, res, resolver, &tables) &&
                        res.ResultAssetRef == "M_Vault.kiteasset" &&
                        res.ResultKind == Kite::ChooserResultKind::AnimationMontage,
                    "All 5 column kinds + priority sorting select Vault montage");

        // Nested evaluation.
        Kite::ChooserEvalContext ctxNested;
        ctxNested.SetBool("Grounded", true);
        ctxNested.SetBool("Crouching", true);
        ok &= Check(mainBin->Evaluate(ctxNested, res, resolver, &tables) &&
                        res.ResultAssetRef == "DB_Crouch.kiteasset",
                    "Nested ChooserTable resolves to DB_Crouch");

        // Fallback evaluation.
        Kite::ChooserEvalContext ctxAir;
        ctxAir.SetBool("Grounded", false);
        ok &= Check(mainBin->Evaluate(ctxAir, res, resolver, &tables) &&
                        res.ResultAssetRef == "DB_Air.kiteasset",
                    "ChooserTable returns fallback when no row matches");

        // Cycle detection guard (Self -> Self).
        Kite::ChooserTableDefinition cycDef;
        cycDef.Id = Kite::GenerateAnimationId();
        cycDef.Name = "Cyclic";
        Kite::ChooserRowDefinition cycRow;
        cycRow.Name = "Loop";
        cycRow.ResultKind = Kite::ChooserResultKind::ChooserTable;
        cycRow.ResultAssetRef = "Cyclic.kiteasset";
        cycDef.Rows = { cycRow };
        auto cycTable = Kite::ChooserTable::Compile(cycDef);
        std::unordered_map<std::string, const Kite::ChooserTable*> cycMap{
            { "Cyclic.kiteasset", cycTable.get() }
        };
        const bool cycOk = cycTable->Evaluate(Kite::ChooserEvalContext{}, res, resolver, &cycMap);
        ok &= Check(!cycOk && res.HitCycleOrDepthLimit, "Nested ChooserTable cycle guard catches self-cycle");

        // Zero-alloc & latency benchmark across 1,000 evaluations (non-nested fast path).
        const auto t0 = std::chrono::steady_clock::now();
        g_HeapAllocCount = 0u;
        g_CountHeapAllocs = true;
        bool evalAllOk = true;
        for (int i = 0; i < 1000; ++i) {
            evalAllOk &= mainBin->Evaluate(ctxVault, res);
        }
        g_CountHeapAllocs = false;
        const auto t1 = std::chrono::steady_clock::now();
        const double avgUs = std::chrono::duration<double, std::micro>(t1 - t0).count() / 1000.0;
        std::cout << "[M64 Benchmark] ChooserTable avg eval latency = " << avgUs << " us, heap allocs = " << g_HeapAllocCount << "\n";
        ok &= Check(evalAllOk && g_HeapAllocCount == 0u, "ChooserTable::Evaluate performs 0 heap allocations");
        ok &= Check(avgUs <= 2.0, "ChooserTable::Evaluate avg latency <= 2.0 us");
        return ok;
    }

    bool TestSelectByChooserAndStrictVFSPack() {
        std::cout << "[M64-B1.2] Running TestSelectByChooserAndStrictVFSPack...\n";
        bool ok = true;
        ScopedTempDir tmp("StrictVFS");
        const auto assetsDir = tmp.Root / "assets";
        std::filesystem::create_directories(assetsDir);

        const auto rigDef = MakeRigDef();
        std::string err;
        ok &= Check(Kite::AnimationAssetCodec::SaveSkeleton((assetsDir / "Rig.kiteasset").string(), rigDef, &err),
                    "Save Rig.kiteasset");
        auto rig = Kite::BuildAnimationSkeleton(rigDef);

        auto cIdle = MakeDirectionalClip("Idle", *rig, glm::vec3(0, 0, 0), 0.1f, 0.8f);
        auto cRun  = MakeDirectionalClip("Run", *rig, glm::vec3(0, 0, 4), 0.6f, 0.8f);
        auto saveClip = [&](const std::string& file, const Kite::AnimationClip& c) {
            Kite::AnimationClipDefinition cd;
            cd.SchemaVersion = 1u; cd.Id = Kite::GenerateAnimationId();
            cd.Name = c.GetName(); cd.Duration = c.GetDuration(); cd.FrameRate = c.GetTicksPerSecond();
            cd.SkeletonRef = "Rig.kiteasset"; cd.CompatibilitySignature = rigDef.CompatibilitySignature;
            cd.RootMotion = c.GetRootMotion(); cd.Channels = c.GetChannels();
            return Kite::AnimationAssetCodec::SaveAnimationClipInline((assetsDir / file).string(), cd, &err);
        };
        ok &= Check(saveClip("Idle.kiteasset", *cIdle) && saveClip("Run.kiteasset", *cRun), "Save clip assets");

        Kite::PoseSearchDatabaseDefinition dbIdleDef;
        dbIdleDef.Id = Kite::GenerateAnimationId(); dbIdleDef.Name = "DB_Idle";
        dbIdleDef.SkeletonRef = "Rig.kiteasset"; dbIdleDef.CompatibilitySignature = rigDef.CompatibilitySignature;
        dbIdleDef.ClipRefs = { "Idle.kiteasset" };
        Kite::PoseSearchDatabaseDefinition dbRunDef = dbIdleDef;
        dbRunDef.Id = Kite::GenerateAnimationId(); dbRunDef.Name = "DB_Run";
        dbRunDef.ClipRefs = { "Run.kiteasset" };
        ok &= Check(Kite::AnimationAssetCodec::SavePoseSearchDatabase((assetsDir / "DB_Idle.kiteasset").string(), dbIdleDef, &err) &&
                    Kite::AnimationAssetCodec::SavePoseSearchDatabase((assetsDir / "DB_Run.kiteasset").string(), dbRunDef, &err),
                    "Save DB_Idle & DB_Run");

        Kite::ChooserTableDefinition chDef;
        chDef.Id = Kite::GenerateAnimationId(); chDef.Name = "CHT_Loco";
        chDef.Columns = { { "Moving", Kite::ChooserColumnKind::Bool } };
        Kite::ChooserRowDefinition rMove;
        rMove.Name = "Move"; rMove.Priority = 10;
        rMove.ResultKind = Kite::ChooserResultKind::PoseSearchDatabase;
        rMove.ResultAssetRef = "DB_Run.kiteasset";
        Kite::ChooserCellPredicate eqTrue; eqTrue.Op = Kite::ChooserCellMatchOp::Equal; eqTrue.BoolValue = true;
        rMove.Cells = { eqTrue };
        chDef.Rows = { rMove };
        chDef.FallbackResultKind = Kite::ChooserResultKind::PoseSearchDatabase;
        chDef.FallbackAssetRef = "DB_Idle.kiteasset";
        ok &= Check(Kite::AnimationAssetCodec::SaveChooserTable((assetsDir / "CHT_Loco.kiteasset").string(), chDef, &err),
                    "Save CHT_Loco.kiteasset");

        // Verify SelectByChooser PoseVM node switches active DB based on Bool parameter.
        std::shared_ptr<Kite::PoseSearchDatabase> dbIdle, dbRun;
        auto schema = Kite::PoseSearchSchemaDefinition::CreateDefaultPastFutureSchema("pelvis", "foot_l", "foot_r");
        Kite::PoseSearchDatabase::BuildFromClipsWithSchema(dbIdleDef, schema, *rig, { cIdle }, dbIdle, &err);
        Kite::PoseSearchDatabase::BuildFromClipsWithSchema(dbRunDef, schema, *rig, { cRun }, dbRun, &err);
        auto chCompiled = Kite::ChooserTable::Compile(chDef);

        Kite::AnimatorControllerDefinition ctrlDef;
        ctrlDef.SchemaVersion = 1u; ctrlDef.Id = Kite::GenerateAnimationId();
        ctrlDef.Name = "ChooserCtrl";
        ctrlDef.SkeletonRef = "Rig.kiteasset";
        ctrlDef.CompatibilitySignature = rigDef.CompatibilitySignature;
        ctrlDef.Parameters.push_back({ "p-mov", "Moving", Kite::AnimatorParameterType::Bool, false });
        Kite::StateDefinition st;
        st.Id = "st-mm"; st.Name = "LocoMM"; st.NodeType = Kite::AnimationNodeType::MotionMatching;
        st.MotionAssetRef = "DB_Idle.kiteasset"; st.Loop = true;
        ctrlDef.States.push_back(st); ctrlDef.EntryStateId = st.Id;

        Kite::PoseGraphNodeDefinition smN{ "n-sm", "StateMachine", "StateMachine" };
        Kite::PoseGraphNodeDefinition chN{ "n-ch", "Chooser", "SelectByChooser" };
        chN.TargetRef = "CHT_Loco.kiteasset";
        Kite::PoseGraphNodeDefinition outN{ "n-out", "OutputPose", "OutputPose" };
        ctrlDef.PoseGraphNodes = { smN, chN, outN };
        ctrlDef.PoseGraphLinks = {
            { "l1", "n-sm", "n-ch", "Input" },
            { "l2", "n-ch", "n-out", "Input" }
        };
        Kite::ControllerCompileExtras extras;
        extras.PoseSearchDatabases["DB_Idle.kiteasset"] = dbIdle;
        extras.PoseSearchDatabases["DB_Run.kiteasset"] = dbRun;
        extras.ChooserTables["CHT_Loco.kiteasset"] = chCompiled;
        std::unordered_map<std::string, std::shared_ptr<const Kite::AnimationClip>> clipMap{
            { "Idle.kiteasset", cIdle }, { "Run.kiteasset", cRun }
        };
        auto prog = Kite::CompiledControllerProgram::Compile(ctrlDef, rig, clipMap, &err, &extras);
        ok &= Check(prog != nullptr, ("Compile SelectByChooser controller: " + err).c_str());
        if (prog) {
            Kite::AnimatorInstanceState inst;
            inst.Initialize(prog);
            inst.SetMotionMatchInterruptMode(Kite::MotionMatchInterruptMode::InterruptOnDatabaseChange);
            inst.SetBool("Moving", true);
            inst.StepFixed(1.0f / 60.0f);
            ok &= Check(inst.GetActivePoseSearchDatabase() == dbRun &&
                            inst.GetLastMotionMatchCostBreakdown().DatabaseChanged,
                        "SelectByChooser switches active PoseSearchDatabase to DB_Run on the same tick (zero lag)");
        }

        // Save controller so CookGraphBuilder traces Scene -> Controller -> ChooserTable -> PoseSearchDatabase.
        ok &= Check(Kite::AnimationAssetCodec::SaveAnimatorController(
                        (assetsDir / "Ctrl.kiteasset").string(), ctrlDef, &err),
                    "Save Ctrl.kiteasset");

        // Strict VFS KTPK v2 pack & load round-trip for ChooserTable -> PoseSearchDatabase.
        {
            std::ofstream ofs(assetsDir / "Start.kitescene");
            ofs << "Scene: M64ChooserScene\n"
                << "Entities:\n"
                << "  - Entity: 100\n"
                << "    TagComponent:\n"
                << "      Tag: Actor\n"
                << "    TransformComponent:\n"
                << "      Translation: [0, 0, 0]\n"
                << "      Rotation: [1, 0, 0, 0]\n"
                << "      Scale: [1, 1, 1]\n"
                << "    AnimatorComponent:\n"
                << "      ControllerPath: Ctrl.kiteasset\n";
        }
        const auto projPath = tmp.Root / "Project.kiteproj";
        {
            std::ofstream ofs(projPath);
            ofs << "Project:\n"
                << "  Name: M64ChooserVFS\n"
                << "  StartScene: Start.kitescene\n"
                << "  AssetDirectory: assets\n"
                << "  EnableScripting: false\n";
        }
        Kite::CookSettings cs{};
        cs.ProjectPath = projPath;
        cs.AssetDirectory = assetsDir;
        cs.OutputDirectory = tmp.Root / "export";
        cs.CopyExecutables = false;
        cs.IncludeShaders = false;
        cs.PrewarmShaders = false;
        cs.CookPhysicsShapes = false;
        cs.CookNavMeshes = false;
        cs.CookTextures = false;
        cs.RunAssetLintPreflight = false;
        cs.VerifyStagedPackageIntegrity = true;
        cs.VerifyStagedRuntimeContent = false;
        cs.ValidatePluginDocument = [](const std::filesystem::path&, std::string&) { return true; };
        const Kite::CookResult cookRes = Kite::ProjectCooker::CookProject(cs);
        ok &= Check(cookRes.Success, ("ProjectCooker cooks ChooserTable KTDC CHSR: " + cookRes.ErrorMessage).c_str());
        if (cookRes.Success) {
            Kite::AnimationResourceCache::Get().Clear();
            const bool mounted = Kite::FileSystem::MountPackage(cookRes.PackagePath);
            ok &= Check(mounted, "Mount KTPK v2 package for ChooserTable Strict VFS test");
            if (mounted) {
                Kite::FileSystem::SetStrictPackageMode(true);
                std::string loadDiag;
                const auto vfsCh = Kite::LoadChooserTableResource("CHT_Loco.kiteasset", {}, &loadDiag);
                ok &= Check(vfsCh != nullptr && vfsCh->GetRowCount() == 1u,
                            ("Strict VFS loads cooked KTDC CHSR ChooserTable: " + loadDiag).c_str());
                Kite::FileSystem::SetStrictPackageMode(false);
                Kite::FileSystem::UnmountPackage();
            }
        }
        return ok;
    }

    bool TestMirroredCurveSwapAndFootLocking() {
        std::cout << "[M64-B1.2] Running TestMirroredCurveSwapAndFootLocking...\n";
        bool ok = true;

        const auto rigDef = MakeRigDef();
        auto rig = Kite::BuildAnimationSkeleton(rigDef);
        std::vector<size_t> evalOrder;
        ok &= Check(rig->BuildEvaluationOrder(evalOrder), "BuildEvaluationOrder for mirrored curve test");

        // Build a clip with FootLock_L = 1.0 and FootLock_R = 0.0.
        auto clip = MakeDirectionalClip("LockClip", *rig, glm::vec3(0, 0, 2.0f), 0.3f);
        Kite::AnimationFloatCurve cL, cR;
        cL.Id = "fl"; cL.Name = "FootLock_L"; cL.Interpolation = Kite::AnimationInterpolation::Linear;
        cL.Keys = { { 0.0f, 1.0f }, { clip->GetDuration(), 1.0f } };
        cR.Id = "fr"; cR.Name = "FootLock_R"; cR.Interpolation = Kite::AnimationInterpolation::Linear;
        cR.Keys = { { 0.0f, 0.0f }, { clip->GetDuration(), 0.0f } };
        clip->SetCurves({ cL, cR });

        auto schema = Kite::PoseSearchSchemaDefinition::CreateDefaultPastFutureSchema("pelvis", "foot_l", "foot_r");
        Kite::PoseSearchDatabaseDefinition dbDef;
        dbDef.Id = Kite::GenerateAnimationId();
        dbDef.Name = "LockDB";
        dbDef.SkeletonRef = "Rig.kiteasset";
        dbDef.CompatibilitySignature = rigDef.CompatibilitySignature;
        dbDef.SampleRate = 30.0f;
        dbDef.InertializeDuration = 0.25f;
        dbDef.ClipRefs = { "LockClip.kiteasset" };

        std::shared_ptr<Kite::PoseSearchDatabase> db;
        std::string err;
        ok &= Check(Kite::PoseSearchDatabase::BuildFromClipsWithSchema(dbDef, schema, *rig, { clip }, db, &err) && db,
                    ("Build LockDB succeeds: " + err).c_str());
        if (!db) return false;

        Kite::AnimatorControllerDefinition ctrlDef;
        ctrlDef.SchemaVersion = 1u;
        ctrlDef.Id = Kite::GenerateAnimationId();
        ctrlDef.Name = "MirrorCurveCtrl";
        ctrlDef.CompatibilitySignature = rigDef.CompatibilitySignature;
        Kite::StateDefinition st;
        st.Id = "st-mm"; st.Name = "MM";
        st.NodeType = Kite::AnimationNodeType::MotionMatching;
        st.MotionAssetRef = "LockDB.kiteasset";
        st.Loop = true;
        ctrlDef.States.push_back(st);
        ctrlDef.EntryStateId = st.Id;

        Kite::ControllerCompileExtras extras;
        extras.PoseSearchDatabases["LockDB.kiteasset"] = db;
        std::unordered_map<std::string, std::shared_ptr<const Kite::AnimationClip>> clips{
            { "LockClip.kiteasset", clip }
        };
        auto prog = Kite::CompiledControllerProgram::Compile(ctrlDef, rig, clips, &err, &extras);
        ok &= Check(prog != nullptr, ("Compile MirrorCurveCtrl: " + err).c_str());
        if (!prog) return false;

        const int32_t idxL = prog->FindCurveIndex("FootLock_L");
        const int32_t idxR = prog->FindCurveIndex("FootLock_R");
        ok &= Check(idxL >= 0 && idxR >= 0 && idxL != idxR, "FootLock_L and FootLock_R registered in program");
        ok &= Check(prog->MirroredCurvePartner.size() == prog->CurveNames.size() &&
                    prog->MirroredCurvePartner[static_cast<size_t>(idxL)] == idxR &&
                    prog->MirroredCurvePartner[static_cast<size_t>(idxR)] == idxL,
                    "MirroredCurvePartner pairs FootLock_L <-> FootLock_R");

        // Verify single-layer mirrored curve swap + 2-layer weighted curve blend via simulated-proxy replication API.
        Kite::AnimatorInstanceState inst;
        inst.Initialize(prog);
        inst.ConfigureMotionMatchBlendStack(4u, Kite::BlendStackCurveMode::Quintic);
        inst.SetMotionMatchSimulatedProxy(true);

        const auto repMirrored = Kite::PackReplicatedMotionMatchState(
            "LockDB", 0, 0.0f, 0.25f, /*mirrored=*/true, /*loop=*/true, /*isBlendSpace=*/false, 1u);
        ok &= Check(inst.ApplyReplicatedMotionMatchState(repMirrored), "Apply mirrored replicated MotionMatch state");
        inst.EvaluateCurrentPose();
        const float sL = inst.GetCurveValue("FootLock_L", -1.0f);
        const float sR = inst.GetCurveValue("FootLock_R", -1.0f);
        ok &= Check(std::abs(sL - 0.0f) < 1e-3f && std::abs(sR - 1.0f) < 1e-3f,
                    "Single-layer mirrored MotionMatchBlendStack swaps FootLock_L <-> FootLock_R");

        // Push unmirrored layer on top and step halfway through blend -> both curves should be strictly inside (0,1).
        const auto repUnmirrored = Kite::PackReplicatedMotionMatchState(
            "LockDB", 0, 0.0f, 0.25f, /*mirrored=*/false, /*loop=*/true, /*isBlendSpace=*/false, 2u);
        ok &= Check(inst.ApplyReplicatedMotionMatchState(repUnmirrored), "Apply unmirrored replicated MotionMatch state");
        for (int i = 0; i < 8; ++i) {
            inst.StepFixed(1.0f / 60.0f);
        }
        const float bL = inst.GetCurveValue("FootLock_L", -1.0f);
        const float bR = inst.GetCurveValue("FootLock_R", -1.0f);
        std::cout << "  Mirrored blend curves: single=(L=" << sL << ", R=" << sR
                  << ") blend=(L=" << bL << ", R=" << bR << ")\n";
        ok &= Check(bL > 0.1f && bL < 0.9f && bR > 0.1f && bR < 0.9f && std::abs((bL + bR) - 1.0f) < 1e-3f,
                    "Two-layer BlendStack blends mirrored + unmirrored FootLock curves smoothly");

        // Verify LocomotionWarpingSolver locks planted foot on a 2-bone leg rig (hip -> knee -> ankle)
        // using the sampled FootLock curve value and releases cleanly when dropped below threshold.
        Kite::SkeletonDefinition legRigDef;
        legRigDef.SchemaVersion = 1u;
        legRigDef.Id = Kite::GenerateAnimationId();
        legRigDef.Name = "M64LegRig";
        legRigDef.Bones = {
            MakeBone("root", -1, glm::vec3(0.0f)),
            MakeBone("pelvis", 0, glm::vec3(0.0f, 0.85f, 0.0f)),
            MakeBone("thigh_l", 1, glm::vec3(-0.12f, -0.05f, 0.0f)),
            MakeBone("calf_l", 2, glm::vec3(0.0f, -0.45f, 0.0f)),
            MakeBone("foot_l", 3, glm::vec3(0.0f, -0.45f, 0.0f)),
            MakeBone("thigh_r", 1, glm::vec3(0.12f, -0.05f, 0.0f)),
            MakeBone("calf_r", 5, glm::vec3(0.0f, -0.45f, 0.0f)),
            MakeBone("foot_r", 6, glm::vec3(0.0f, -0.45f, 0.0f))
        };
        {
            std::vector<glm::mat4> legBindG(legRigDef.Bones.size(), glm::mat4(1.0f));
            for (size_t i = 0; i < legRigDef.Bones.size(); ++i) {
                const int p = legRigDef.Bones[i].ParentID;
                legBindG[i] = (p >= 0)
                    ? (legBindG[static_cast<size_t>(p)] * legRigDef.Bones[i].LocalTransform)
                    : legRigDef.Bones[i].LocalTransform;
                legRigDef.Bones[i].InverseBindMatrix = glm::inverse(legBindG[i]);
            }
            legRigDef.CompatibilitySignature = Kite::SkeletonDefinition::ComputeSignature(legRigDef.Bones);
        }
        auto legRig = Kite::BuildAnimationSkeleton(legRigDef);
        std::vector<size_t> legEvalOrder;
        ok &= Check(legRig && legRig->BuildEvaluationOrder(legEvalOrder), "Build leg rig eval order");

        Kite::LocomotionWarpingConfig lwCfg{};
        lwCfg.Enabled = true;
        lwCfg.PelvisBoneName = "pelvis";
        lwCfg.EnableFootLocking = true;
        lwCfg.LockCurveThreshold = 0.5f;
        lwCfg.LockReleaseBlendRate = 20.0f;
        lwCfg.MaxFootLockDistance = 0.50f;
        lwCfg.Feet = {
            { "LeftFoot", "thigh_l", "calf_l", "foot_l", "FootLock_L", glm::vec3(0, 0, 1), 0.995f, 1.0f },
            { "RightFoot", "thigh_r", "calf_r", "foot_r", "FootLock_R", glm::vec3(0, 0, 1), 0.995f, 1.0f }
        };
        Kite::LocomotionWarpingRuntimeState lwState{};
        Kite::AnimationPose pose0;
        pose0.InitFromSkeletonBindPose(*legRig);
        const int32_t footLIdx = legRig->FindBoneIndex("foot_l");
        float simCurveL = 1.0f;
        float simCurveR = 0.0f;
        Kite::LocomotionWarpingInput lwIn{};
        lwIn.ActorWorldPosD = glm::dvec3(0.0);
        lwIn.ActorWorldMatrix = glm::mat4(1.0f);
        lwIn.GroundVelocityWorld = glm::vec3(0.0f);
        lwIn.IsGrounded = true;
        lwIn.SampleCurveFn = [&](const std::string& name) -> float {
            if (name == "FootLock_L") return simCurveL;
            if (name == "FootLock_R") return simCurveR;
            return 0.0f;
        };
        ok &= Check(Kite::LocomotionWarpingSolver::Solve(pose0, *legRig, legEvalOrder, lwCfg, lwIn, 1.0f / 60.0f, lwState),
                    "LocomotionWarpingSolver frame 0 lock succeeds");
        std::vector<glm::mat4> g0;
        pose0.ComputeGlobalMatricesWithOrder(*legRig, legEvalOrder, g0);
        const glm::vec3 lockedPos0 = glm::vec3(g0[static_cast<size_t>(footLIdx)][3]);

        // Advance actor forward 0.15m while LeftFoot curve stays 1.0 -> world foot stays pinned near lockedPos0.
        Kite::AnimationPose pose1;
        pose1.InitFromSkeletonBindPose(*legRig);
        lwIn.ActorWorldPosD = glm::dvec3(0.0, 0.0, 0.15);
        lwIn.ActorWorldMatrix = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, 0.15f));
        ok &= Check(Kite::LocomotionWarpingSolver::Solve(pose1, *legRig, legEvalOrder, lwCfg, lwIn, 1.0f / 60.0f, lwState),
                    "LocomotionWarpingSolver frame 1 lock succeeds");
        std::vector<glm::mat4> g1;
        pose1.ComputeGlobalMatricesWithOrder(*legRig, legEvalOrder, g1);
        const glm::vec3 lockedWorld1 = glm::vec3(lwIn.ActorWorldMatrix * g1[static_cast<size_t>(footLIdx)][3]);
        const float drift = glm::length(lockedWorld1 - lockedPos0);
        std::cout << "  Planted foot drift after 0.15m actor move: " << drift << "m\n";
        ok &= Check(drift < 0.03f, "Planted foot locked in world space (< 3cm drift)");

        // Drop curve to 0.0 and verify lock releases cleanly.
        simCurveL = 0.0f;
        for (int i = 0; i < 30; ++i) {
            Kite::AnimationPose p;
            p.InitFromSkeletonBindPose(*legRig);
            Kite::LocomotionWarpingSolver::Solve(p, *legRig, legEvalOrder, lwCfg, lwIn, 1.0f / 60.0f, lwState);
        }
        ok &= Check(!lwState.FootStates.empty() && lwState.FootStates[0].LockWeight < 0.05f,
                    "Foot lock weight releases cleanly below threshold");

        // Verify over-stretched foot lock auto-releases even while lock curve remains 1.0.
        lwState.Reset();
        lwCfg.MaxFootLockDistance = 0.20f;
        simCurveL = 1.0f;
        lwIn.ActorWorldPosD = glm::dvec3(0.0);
        lwIn.ActorWorldMatrix = glm::mat4(1.0f);
        {
            Kite::AnimationPose p;
            p.InitFromSkeletonBindPose(*legRig);
            Kite::LocomotionWarpingSolver::Solve(p, *legRig, legEvalOrder, lwCfg, lwIn, 1.0f / 60.0f, lwState);
        }
        ok &= Check(!lwState.FootStates.empty() && lwState.FootStates[0].Anchored && lwState.FootStates[0].LockWeight > 0.99f,
                    "Foot lock anchors initially when curve is 1.0");
        lwIn.ActorWorldPosD = glm::dvec3(0.0, 0.0, 0.40);
        lwIn.ActorWorldMatrix = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, 0.40f));
        for (int i = 0; i < 10; ++i) {
            Kite::AnimationPose p;
            p.InitFromSkeletonBindPose(*legRig);
            Kite::LocomotionWarpingSolver::Solve(p, *legRig, legEvalOrder, lwCfg, lwIn, 1.0f / 60.0f, lwState);
        }
        std::cout << "  Over-stretched LockWeight after 0.40m move (max=0.20m): "
                  << lwState.FootStates[0].LockWeight << "\n";
        ok &= Check(lwState.FootStates[0].LockWeight < 0.5f,
                    "Over-stretched foot lock auto-releases instead of staying stuck at 1.0");

        // Verify MirrorDataTable::MirrorPose preserves cumulative parent scale (Z-up cm FBX rig).
        Kite::SkeletonDefinition cmRigDef;
        cmRigDef.SchemaVersion = 1u;
        cmRigDef.Id = "rig-zup-cm-mirror";
        cmRigDef.Name = "ZUpCmMirrorRig";
        auto addCmBone = [&](const char* name, int parent, const glm::vec3& t, const glm::quat& r, const glm::vec3& s) {
            Kite::Bone b;
            b.Name = name;
            b.ParentID = parent;
            b.HasExplicitBindTRS = true;
            b.BindTranslation = t;
            b.BindRotation = r;
            b.BindScale = s;
            b.LocalTransform = glm::translate(glm::mat4(1.0f), t) * glm::mat4_cast(r) * glm::scale(glm::mat4(1.0f), s);
            cmRigDef.Bones.push_back(std::move(b));
        };
        const glm::quat rxNeg90 = glm::angleAxis(-1.57079633f, glm::vec3(1.0f, 0.0f, 0.0f));
        addCmBone("FBX_Node_0", -1, glm::vec3(0.0f), rxNeg90, glm::vec3(0.01f));
        addCmBone("root", 0, glm::vec3(0.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.0f));
        addCmBone("pelvis", 1, glm::vec3(0.0f, 0.0f, 93.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.0f));
        addCmBone("foot_l", 2, glm::vec3(-12.0f, 0.0f, -85.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.0f));
        addCmBone("foot_r", 2, glm::vec3(12.0f, 0.0f, -85.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.0f));
        {
            std::vector<glm::mat4> cmG(cmRigDef.Bones.size(), glm::mat4(1.0f));
            for (size_t i = 0; i < cmRigDef.Bones.size(); ++i) {
                const int p = cmRigDef.Bones[i].ParentID;
                cmG[i] = (p >= 0) ? (cmG[static_cast<size_t>(p)] * cmRigDef.Bones[i].LocalTransform) : cmRigDef.Bones[i].LocalTransform;
                cmRigDef.Bones[i].InverseBindMatrix = glm::inverse(cmG[i]);
            }
            cmRigDef.CompatibilitySignature = Kite::SkeletonDefinition::ComputeSignature(cmRigDef.Bones);
        }
        auto cmRig = Kite::BuildAnimationSkeleton(cmRigDef);
        std::vector<size_t> cmEvalOrder;
        ok &= Check(cmRig && cmRig->BuildEvaluationOrder(cmEvalOrder), "Build Z-up cm rig eval order");
        auto cmMirDef = Kite::MirrorDataTable::AutoGeneratePairs(*cmRig, Kite::MirrorAxis::X, "CmMirror");
        std::string mirErr;
        auto cmMir = Kite::MirrorDataTable::Compile(cmMirDef, *cmRig, &mirErr);
        ok &= Check(cmMir != nullptr, ("Compile Z-up cm MirrorDataTable: " + mirErr).c_str());
        if (cmRig && cmMir) {
            Kite::AnimationPose srcCm, dstCm;
            srcCm.InitFromSkeletonBindPose(*cmRig);
            dstCm.InitFromSkeletonBindPose(*cmRig);
            const int32_t pelvisIdx = cmRig->FindBoneIndex("pelvis");
            const int32_t flIdx = cmRig->FindBoneIndex("foot_l");
            const int32_t frIdx = cmRig->FindBoneIndex("foot_r");
            // Move left foot slightly forward (local -Y in Z-up cm rig -> actor +Z) & asymmetric X.
            srcCm.Transforms[static_cast<size_t>(flIdx)].Translation = glm::vec3(-18.0f, -10.0f, -85.0f);
            srcCm.Transforms[static_cast<size_t>(frIdx)].Translation = glm::vec3(10.0f, 5.0f, -85.0f);
            std::vector<glm::mat4> srcG, dstG;
            srcCm.ComputeGlobalMatricesWithOrder(*cmRig, cmEvalOrder, srcG);
            cmMir->MirrorPose(srcCm, dstCm);
            dstCm.ComputeGlobalMatricesWithOrder(*cmRig, cmEvalOrder, dstG);
            const glm::vec3 srcPel = glm::vec3(srcG[static_cast<size_t>(pelvisIdx)][3]);
            const glm::vec3 dstPel = glm::vec3(dstG[static_cast<size_t>(pelvisIdx)][3]);
            const glm::vec3 srcFL = glm::vec3(srcG[static_cast<size_t>(flIdx)][3]);
            const glm::vec3 dstFR = glm::vec3(dstG[static_cast<size_t>(frIdx)][3]);
            std::cout << "  Z-up cm mirror pelvis.y=" << dstPel.y << "m (expected ~" << srcPel.y
                      << "m), srcFL.x=" << srcFL.x << " dstFR.x=" << dstFR.x << "\n";
            ok &= Check(std::abs(dstPel.y - srcPel.y) < 1e-3f && dstPel.y > 0.90f,
                        "MirrorPose preserves cumulative 0.01 parent scale on pelvis");
            ok &= Check(std::abs(dstFR.x + srcFL.x) < 1e-3f && std::abs(dstFR.z - srcFL.z) < 1e-3f,
                        "MirrorPose mirrors foot_l -> foot_r accurately across X in actor meters");
        }
        return ok;
    }

    bool TestDeadBlendContinuityAndZeroAlloc() {
        std::cout << "[M64-DeadBlend] Running TestDeadBlendContinuityAndZeroAlloc...\n";
        bool ok = true;

        const auto rigDef = MakeRigDef();
        auto rig = Kite::BuildAnimationSkeleton(rigDef);
        auto cFwd = MakeDirectionalClip("Fwd", *rig, glm::vec3(0, 0, 3), 0.7f);
        auto cBack = MakeDirectionalClip("Back", *rig, glm::vec3(0, 0, -3), -0.9f);
        auto cLeft = MakeDirectionalClip("Left", *rig, glm::vec3(-3, 0, 0), 1.1f);

        auto schema = Kite::PoseSearchSchemaDefinition::CreateDefaultPastFutureSchema("pelvis", "foot_l", "foot_r");
        Kite::PoseSearchDatabaseDefinition dbDef;
        dbDef.Id = Kite::GenerateAnimationId();
        dbDef.Name = "DeadBlendDB";
        dbDef.SkeletonRef = "Rig.kiteasset";
        dbDef.CompatibilitySignature = rigDef.CompatibilitySignature;
        dbDef.SampleRate = 30.0f;
        dbDef.InertializeDuration = 0.25f;
        dbDef.ClipRefs = { "Fwd.kiteasset", "Back.kiteasset", "Left.kiteasset" };

        std::shared_ptr<Kite::PoseSearchDatabase> db;
        std::string err;
        ok &= Check(Kite::PoseSearchDatabase::BuildFromClipsWithSchema(
                        dbDef, schema, *rig, { cFwd, cBack, cLeft }, db, &err) && db,
                    ("Build DeadBlendDB succeeds: " + err).c_str());
        if (!db) return false;

        Kite::AnimatorControllerDefinition ctrlDef;
        ctrlDef.SchemaVersion = 1u;
        ctrlDef.Id = Kite::GenerateAnimationId();
        ctrlDef.Name = "DeadBlendCtrl";
        ctrlDef.CompatibilitySignature = rigDef.CompatibilitySignature;
        Kite::StateDefinition st;
        st.Id = "st-mm";
        st.Name = "LocoMM";
        st.NodeType = Kite::AnimationNodeType::MotionMatching;
        st.MotionAssetRef = "DeadBlendDB.kiteasset";
        st.Loop = true;
        ctrlDef.States.push_back(st);
        ctrlDef.EntryStateId = st.Id;

        Kite::ControllerCompileExtras extras;
        extras.PoseSearchDatabases["DeadBlendDB.kiteasset"] = db;
        std::unordered_map<std::string, std::shared_ptr<const Kite::AnimationClip>> clips{
            { "Fwd.kiteasset", cFwd }, { "Back.kiteasset", cBack }, { "Left.kiteasset", cLeft }
        };
        auto prog = Kite::CompiledControllerProgram::Compile(ctrlDef, rig, clips, &err, &extras);
        ok &= Check(prog != nullptr, ("Compile DeadBlend controller: " + err).c_str());
        if (!prog) return false;

        Kite::AnimatorInstanceState inst;
        inst.Initialize(prog);
        inst.SetMotionMatchBlendMode(Kite::MotionMatchBlendMode::DeadBlend);
        inst.SetDeadBlendDecayRate(10.0f);
        inst.SetMotionMatchInterruptMode(Kite::MotionMatchInterruptMode::ForceInterrupt);

        const float dt = 1.0f / 60.0f;
        inst.SetMotionMatchQuery(MakeDirQuery(glm::vec2(0, 3)));
        for (int i = 0; i < 6; ++i) {
            inst.StepFixed(dt);
        }
        const Kite::AnimationPose beforeJump = inst.GetCurrentPose();

        // Trigger abrupt reversal jump and measure zero heap allocs + continuity.
        g_HeapAllocCount = 0u;
        g_CountHeapAllocs = true;
        inst.SetMotionMatchQuery(MakeDirQuery(glm::vec2(0, -3)));
        inst.StepFixed(dt);
        const size_t allocsOnJump = g_HeapAllocCount;
        g_CountHeapAllocs = false;

        ok &= Check(allocsOnJump == 0u, "DeadBlend jump performs zero heap allocations");
        ok &= Check(inst.GetMotionMatchBlendStack().GetActiveLayerCount() == 1u,
                    "DeadBlend keeps BlendStack at exactly 1 active layer");
        ok &= Check(inst.IsDeadBlendActive(), "DeadBlend activates on Motion Matching clip jump");
        ok &= Check(PoseIsFinite(inst.GetCurrentPose()), "DeadBlend pose finite on jump frame");

        const Kite::AnimationPose onJump = inst.GetCurrentPose();
        float jumpFrameMaxDelta = 0.0f;
        for (size_t b = 2; b < rig->GetBoneCount(); ++b) {
            const float dotAbs = std::clamp(std::abs(glm::dot(
                glm::normalize(beforeJump.Transforms[b].Rotation),
                glm::normalize(onJump.Transforms[b].Rotation))), 0.0f, 1.0f);
            jumpFrameMaxDelta = std::max(jumpFrameMaxDelta, 2.0f * std::acos(dotAbs));
        }
        ok &= Check(jumpFrameMaxDelta < 0.25f, "DeadBlend preserves C0/C1 continuity on abrupt clip jump");

        // Trigger a second consecutive jump mid-blend to verify re-capture stability.
        inst.SetMotionMatchQuery(MakeDirQuery(glm::vec2(-3, 0)));
        inst.StepFixed(dt);
        ok &= Check(inst.GetMotionMatchBlendStack().GetActiveLayerCount() == 1u,
                    "Consecutive DeadBlend jump keeps stack at 1 active layer");
        ok &= Check(inst.IsDeadBlendActive(), "DeadBlend remains active across consecutive jump");
        ok &= Check(PoseIsFinite(inst.GetCurrentPose()), "DeadBlend pose finite on mid-blend re-jump");

        // Let blend complete and verify DeadBlend cleanly deactivates and converges.
        for (int i = 0; i < 30; ++i) {
            g_HeapAllocCount = 0u;
            g_CountHeapAllocs = true;
            inst.StepFixed(dt);
            const size_t stepAllocs = g_HeapAllocCount;
            g_CountHeapAllocs = false;
            ok &= Check(stepAllocs == 0u, "DeadBlend steady-state step performs zero heap allocations");
            ok &= Check(PoseIsFinite(inst.GetCurrentPose()), "DeadBlend pose finite during decay");
        }
        ok &= Check(!inst.IsDeadBlendActive(), "DeadBlend deactivates after blend duration elapses");
        return ok;
    }

    bool TestOffsetRootBoneDecouplingAndZUpScale() {
        std::cout << "[M64-OffsetRootBone] Running TestOffsetRootBoneDecouplingAndZUpScale...\n";
        bool ok = true;

        // 1. Y-up meter rig: absorb capsule/root-motion divergence, clamp, release, teleport reset.
        const auto yUpDef = MakeRigDef();
        auto yUpRig = Kite::BuildAnimationSkeleton(yUpDef);
        std::vector<size_t> evalOrder;
        ok &= Check(yUpRig && yUpRig->BuildEvaluationOrder(evalOrder), "Build Y-up rig eval order");

        Kite::AnimationPose pose;
        pose.InitFromSkeletonBindPose(*yUpRig);
        Kite::OffsetRootBoneConfig cfg;
        cfg.Enabled = true;
        cfg.RootBoneName = "root";
        cfg.MaxTranslationOffset = 0.22f;
        cfg.MaxYawOffsetRadians = 0.60f;
        cfg.TranslationReleaseRate = 6.0f;
        cfg.YawReleaseRate = 6.0f;
        cfg.SpeedReleaseScale = 1.5f;

        Kite::OffsetRootBoneRuntimeState state;
        Kite::OffsetRootBoneInput inp;
        inp.ActorWorldPosD = glm::dvec3(0.0);
        inp.ActorWorldMatrix = glm::mat4(1.0f);
        inp.GroundVelocityWorld = glm::vec3(0.0f, 0.0f, 0.0f);
        inp.IsGrounded = true;

        const float dt = 1.0f / 60.0f;
        ok &= Check(Kite::OffsetRootBoneSolver::Solve(pose, *yUpRig, evalOrder, cfg, inp, dt, state),
                    "OffsetRootBone init tick succeeds");
        ok &= Check(glm::length(state.OffsetWorldXZ) < 1e-5f, "Zero offset on init tick");

        // Feed huge mismatch (1.0m forward RM, 0.0m capsule move, 1.5 rad yaw RM) -> must clamp cleanly.
        inp.RootMotionLocalTranslation = glm::vec3(0.0f, 0.0f, 1.0f);
        inp.RootMotionYawRadians = 1.5f;
        pose.InitFromSkeletonBindPose(*yUpRig);
        ok &= Check(Kite::OffsetRootBoneSolver::Solve(pose, *yUpRig, evalOrder, cfg, inp, dt, state),
                    "OffsetRootBone divergence tick succeeds");
        ok &= Check(glm::length(state.OffsetWorldXZ) <= cfg.MaxTranslationOffset + 1e-4f,
                    "OffsetRootBone clamps horizontal translation offset");
        ok &= Check(std::abs(state.OffsetYawRadians) <= cfg.MaxYawOffsetRadians + 1e-4f,
                    "OffsetRootBone clamps yaw offset");
        ok &= Check(pose.Transforms[0].Translation.z > 0.15f,
                    "OffsetRootBone shifts root bone translation in actor meters");

        // Release smoothly back to zero with no further mismatch.
        inp.RootMotionLocalTranslation = glm::vec3(0.0f);
        inp.RootMotionYawRadians = 0.0f;
        inp.GroundVelocityWorld = glm::vec3(0.0f, 0.0f, 4.0f);
        for (int i = 0; i < 60; ++i) {
            pose.InitFromSkeletonBindPose(*yUpRig);
            ok &= Check(Kite::OffsetRootBoneSolver::Solve(pose, *yUpRig, evalOrder, cfg, inp, dt, state),
                        "OffsetRootBone release tick succeeds");
        }
        ok &= Check(glm::length(state.OffsetWorldXZ) < 0.01f && std::abs(state.OffsetYawRadians) < 0.01f,
                    "OffsetRootBone releases smoothly toward zero");

        // Teleport reset.
        inp.RootMotionLocalTranslation = glm::vec3(0.2f, 0.0f, 0.0f);
        pose.InitFromSkeletonBindPose(*yUpRig);
        Kite::OffsetRootBoneSolver::Solve(pose, *yUpRig, evalOrder, cfg, inp, dt, state);
        inp.ActorWorldPosD = glm::dvec3(10.0, 0.0, 0.0);
        pose.InitFromSkeletonBindPose(*yUpRig);
        Kite::OffsetRootBoneSolver::Solve(pose, *yUpRig, evalOrder, cfg, inp, dt, state);
        ok &= Check(glm::length(state.OffsetWorldXZ) < 1e-5f && std::abs(state.OffsetYawRadians) < 1e-5f,
                    "OffsetRootBone resets cleanly on teleport");

        // 2. Z-up cm rig (FBX_Node_0 has R_x(-90) + scale 0.01): 0.20m actor offset must move root by ~20cm local!
        Kite::SkeletonDefinition cmRigDef;
        cmRigDef.SchemaVersion = 1u;
        cmRigDef.Id = Kite::GenerateAnimationId();
        cmRigDef.Name = "ZUpCmOffsetRig";
        auto addCmBone = [&](const std::string& name, int parent, const glm::vec3& t, const glm::quat& r, const glm::vec3& s) {
            Kite::Bone b;
            b.Name = name; b.ParentID = parent;
            b.HasExplicitBindTRS = true;
            b.BindTranslation = t; b.BindRotation = r; b.BindScale = s;
            b.LocalTransform = glm::translate(glm::mat4(1.0f), t) * glm::mat4_cast(r) * glm::scale(glm::mat4(1.0f), s);
            cmRigDef.Bones.push_back(std::move(b));
        };
        const glm::quat rxNeg90 = glm::angleAxis(-1.57079633f, glm::vec3(1.0f, 0.0f, 0.0f));
        addCmBone("FBX_Node_0", -1, glm::vec3(0.0f), rxNeg90, glm::vec3(0.01f));
        addCmBone("root", 0, glm::vec3(0.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.0f));
        addCmBone("pelvis", 1, glm::vec3(0.0f, 0.0f, 93.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.0f));
        {
            std::vector<glm::mat4> cmG(cmRigDef.Bones.size(), glm::mat4(1.0f));
            for (size_t i = 0; i < cmRigDef.Bones.size(); ++i) {
                const int p = cmRigDef.Bones[i].ParentID;
                cmG[i] = (p >= 0) ? (cmG[static_cast<size_t>(p)] * cmRigDef.Bones[i].LocalTransform) : cmRigDef.Bones[i].LocalTransform;
                cmRigDef.Bones[i].InverseBindMatrix = glm::inverse(cmG[i]);
            }
            cmRigDef.CompatibilitySignature = Kite::SkeletonDefinition::ComputeSignature(cmRigDef.Bones);
        }
        auto cmRig = Kite::BuildAnimationSkeleton(cmRigDef);
        std::vector<size_t> cmOrder;
        ok &= Check(cmRig && cmRig->BuildEvaluationOrder(cmOrder), "Build Z-up cm rig order");
        Kite::AnimationPose cmPose;
        cmPose.InitFromSkeletonBindPose(*cmRig);
        Kite::OffsetRootBoneRuntimeState cmState;
        Kite::OffsetRootBoneInput cmInp;
        cmInp.ActorWorldPosD = glm::dvec3(0.0);
        cmInp.ActorWorldMatrix = glm::mat4(1.0f);
        Kite::OffsetRootBoneSolver::Solve(cmPose, *cmRig, cmOrder, cfg, cmInp, dt, cmState);

        cmInp.RootMotionLocalTranslation = glm::vec3(0.0f, 0.0f, 0.20f);
        cmInp.RootMotionYawRadians = 0.25f;
        cmPose.InitFromSkeletonBindPose(*cmRig);
        ok &= Check(Kite::OffsetRootBoneSolver::Solve(cmPose, *cmRig, cmOrder, cfg, cmInp, dt, cmState),
                    "Z-up cm OffsetRootBone solve succeeds");
        std::vector<glm::mat4> cmGlobals;
        cmPose.ComputeGlobalMatricesWithOrder(*cmRig, cmOrder, cmGlobals);
        const glm::vec3 rootActorPos(cmGlobals[1][3]);
        std::cout << "  Z-up cm OffsetRootBone actor-space root=(" << rootActorPos.x << ", "
                  << rootActorPos.y << ", " << rootActorPos.z << ")m, expected Z~" << cmState.OffsetWorldXZ.z << "m\n";
        ok &= Check(std::abs(rootActorPos.z - cmState.OffsetWorldXZ.z) < 0.005f && rootActorPos.z > 0.14f,
                    "Z-up cm OffsetRootBone converts actor meters to local cm cleanly");
        ok &= Check(std::abs(cmGlobals[2][3].y - 0.93f) < 0.005f,
                    "Z-up cm OffsetRootBone preserves pelvis height at 0.93m");
        return ok;
    }

    bool TestPelvisSpringDamperAndFootRoll() {
        std::cout << "[M64-PelvisSpring] Running TestPelvisSpringDamperAndFootRoll...\n";
        bool ok = true;

        const float dt = 1.0f / 60.0f;

        // 1. Y-up meter rig: abrupt -0.30m pelvis drop (e.g. Run Loop -> Turn_180)
        const auto rigDef = MakeRigDef();
        auto rig = Kite::BuildAnimationSkeleton(rigDef);
        std::vector<size_t> evalOrder;
        ok &= Check(rig && rig->BuildEvaluationOrder(evalOrder), "Build Y-up rig for PelvisSpring");

        Kite::LocomotionWarpingConfig cfg;
        cfg.Enabled = true;
        cfg.PelvisBoneName = "pelvis";
        cfg.SpineRootBoneName = "";
        cfg.OrientationWeight = 0.0f;
        cfg.StrideWeight = 0.0f;
        cfg.EnableFootLocking = false;
        cfg.EnablePelvisSpring = true;
        cfg.PelvisSpringStiffness = 180.0f;
        cfg.PelvisSpringDampingRatio = 0.95f;
        cfg.MaxPelvisSpringOffset = 0.14f;
        cfg.EnableFootRoll = true;
        cfg.MaxFootRollRadians = 0.21f;
        cfg.Feet = {
            { "Left", "thigh_l", "thigh_l", "foot_l", "", glm::vec3(0, 0, 1), 0.995f, 1.0f },
            { "Right", "thigh_r", "thigh_r", "foot_r", "", glm::vec3(0, 0, 1), 0.995f, 1.0f }
        };
        // Note: thigh_l->foot_l isn't a 3-bone hip-knee-ankle chain in MakeRigDef, so build a proper 3-bone leg for FootRoll.
        Kite::SkeletonDefinition legRigDef;
        legRigDef.SchemaVersion = 1u;
        legRigDef.Id = Kite::GenerateAnimationId();
        legRigDef.Name = "SpringRollRig";
        legRigDef.Bones = {
            MakeBone("root", -1, glm::vec3(0.0f)),
            MakeBone("pelvis", 0, glm::vec3(0.0f, 0.90f, 0.0f)),
            MakeBone("thigh_l", 1, glm::vec3(-0.12f, -0.02f, 0.0f)),
            MakeBone("calf_l", 2, glm::vec3(0.0f, -0.44f, 0.0f)),
            MakeBone("foot_l", 3, glm::vec3(0.0f, -0.42f, 0.0f))
        };
        {
            std::vector<glm::mat4> g(legRigDef.Bones.size(), glm::mat4(1.0f));
            for (size_t i = 0; i < legRigDef.Bones.size(); ++i) {
                const int p = legRigDef.Bones[i].ParentID;
                g[i] = (p >= 0) ? (g[static_cast<size_t>(p)] * legRigDef.Bones[i].LocalTransform) : legRigDef.Bones[i].LocalTransform;
                legRigDef.Bones[i].InverseBindMatrix = glm::inverse(g[i]);
            }
            legRigDef.CompatibilitySignature = Kite::SkeletonDefinition::ComputeSignature(legRigDef.Bones);
        }
        auto legRig = Kite::BuildAnimationSkeleton(legRigDef);
        std::vector<size_t> legOrder;
        ok &= Check(legRig && legRig->BuildEvaluationOrder(legOrder), "Build 3-bone leg rig");
        cfg.Feet = { { "Left", "thigh_l", "calf_l", "foot_l", "", glm::vec3(0, 0, 1), 0.995f, 1.0f } };

        Kite::LocomotionWarpingInput inp;
        inp.ActorWorldPosD = glm::dvec3(0.0);
        inp.ActorWorldMatrix = glm::mat4(1.0f);
        inp.IsGrounded = true;

        Kite::LocomotionWarpingRuntimeState state;
        Kite::AnimationPose pose;
        pose.InitFromSkeletonBindPose(*legRig);
        Kite::LocomotionWarpingSolver::Solve(pose, *legRig, legOrder, cfg, inp, dt, state);
        ok &= Check(std::abs(pose.Transforms[1].Translation.y - 0.90f) < 1e-4f, "Init pelvis spring at 0.90m");

        // Abrupt drop to 0.60m (-0.30m) + simulate forward-descending foot motion for heel-strike roll.
        float firstFrameY = 0.0f;
        float minFootY = 10.0f;
        for (int i = 0; i < 30; ++i) {
            pose.InitFromSkeletonBindPose(*legRig);
            pose.Transforms[1].Translation.y = 0.60f;
            pose.Transforms[2].Rotation = glm::angleAxis(0.15f + 0.02f * static_cast<float>(i), glm::vec3(-1.0f, 0.0f, 0.0f));
            ok &= Check(Kite::LocomotionWarpingSolver::Solve(pose, *legRig, legOrder, cfg, inp, dt, state),
                        "PelvisSpring + FootRoll tick succeeds");
            ok &= Check(PoseIsFinite(pose), "PelvisSpring + FootRoll pose finite");
            if (i == 0) {
                firstFrameY = pose.Transforms[1].Translation.y;
            }
            minFootY = std::min(minFootY, pose.Transforms[1].Translation.y);
        }
        std::cout << "  Pelvis drop 0.90->0.60m: frame1=" << firstFrameY
                  << "m, settled=" << pose.Transforms[1].Translation.y
                  << "m, footPitch=" << state.FootStates[0].SmoothedFootPitch << " rad\n";
        ok &= Check(firstFrameY >= 0.72f && firstFrameY <= 0.76f,
                    "PelvisSpring cushions sudden -0.30m drop within MaxPelvisSpringOffset (0.14m)");
        ok &= Check(std::abs(pose.Transforms[1].Translation.y - 0.60f) < 0.03f,
                    "PelvisSpring converges smoothly to target 0.60m within 0.5s");
        ok &= Check(std::abs(state.FootStates[0].SmoothedFootPitch) <= cfg.MaxFootRollRadians + 1e-4f,
                    "FootRoll pitch stays strictly bounded within MaxFootRollRadians");
        ok &= Check(minFootY > 0.56f, "PelvisSpring does not noticeably overshoot downward");

        // 2. Z-up cm rig (scale 0.01) pelvis spring safety check.
        Kite::SkeletonDefinition cmRigDef;
        cmRigDef.SchemaVersion = 1u;
        cmRigDef.Id = Kite::GenerateAnimationId();
        cmRigDef.Name = "CmSpringRig";
        auto addCmBone = [&](const std::string& name, int parent, const glm::vec3& t, const glm::quat& r, const glm::vec3& s) {
            Kite::Bone b;
            b.Name = name; b.ParentID = parent; b.HasExplicitBindTRS = true;
            b.BindTranslation = t; b.BindRotation = r; b.BindScale = s;
            b.LocalTransform = glm::translate(glm::mat4(1.0f), t) * glm::mat4_cast(r) * glm::scale(glm::mat4(1.0f), s);
            cmRigDef.Bones.push_back(std::move(b));
        };
        const glm::quat rxNeg90 = glm::angleAxis(-1.57079633f, glm::vec3(1.0f, 0.0f, 0.0f));
        addCmBone("FBX_Node_0", -1, glm::vec3(0.0f), rxNeg90, glm::vec3(0.01f));
        addCmBone("root", 0, glm::vec3(0.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.0f));
        addCmBone("pelvis", 1, glm::vec3(0.0f, 0.0f, 90.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.0f));
        {
            std::vector<glm::mat4> cmG(cmRigDef.Bones.size(), glm::mat4(1.0f));
            for (size_t i = 0; i < cmRigDef.Bones.size(); ++i) {
                const int p = cmRigDef.Bones[i].ParentID;
                cmG[i] = (p >= 0) ? (cmG[static_cast<size_t>(p)] * cmRigDef.Bones[i].LocalTransform) : cmRigDef.Bones[i].LocalTransform;
                cmRigDef.Bones[i].InverseBindMatrix = glm::inverse(cmG[i]);
            }
            cmRigDef.CompatibilitySignature = Kite::SkeletonDefinition::ComputeSignature(cmRigDef.Bones);
        }
        auto cmRig = Kite::BuildAnimationSkeleton(cmRigDef);
        std::vector<size_t> cmOrder;
        ok &= Check(cmRig && cmRig->BuildEvaluationOrder(cmOrder), "Build Z-up cm rig for PelvisSpring");
        cfg.Feet.clear();
        Kite::LocomotionWarpingRuntimeState cmState;
        Kite::AnimationPose cmPose;
        cmPose.InitFromSkeletonBindPose(*cmRig);
        Kite::LocomotionWarpingSolver::Solve(cmPose, *cmRig, cmOrder, cfg, inp, dt, cmState);
        cmPose.InitFromSkeletonBindPose(*cmRig);
        cmPose.Transforms[2].Translation.z = 60.0f; // 0.60m drop in cm
        Kite::LocomotionWarpingSolver::Solve(cmPose, *cmRig, cmOrder, cfg, inp, dt, cmState);
        std::vector<glm::mat4> cmG;
        cmPose.ComputeGlobalMatricesWithOrder(*cmRig, cmOrder, cmG);
        std::cout << "  Z-up cm PelvisSpring drop 0.90->0.60m: frame1 actorY=" << cmG[2][3].y << "m\n";
        ok &= Check(cmG[2][3].y >= 0.72f && cmG[2][3].y <= 0.76f,
                    "Z-up cm PelvisSpring converts actor meter offset cleanly to local cm");
        return ok;
    }

} // namespace

int main() {
    bool allOk = true;
    allOk &= TestBlendStackContinuityAndOverflow();
    allOk &= TestInterruptModesAndCostBreakdown();
    allOk &= TestChooserTableAllColumnsNestedZeroAllocAndKTDC();
    allOk &= TestSelectByChooserAndStrictVFSPack();
    allOk &= TestMirroredCurveSwapAndFootLocking();
    allOk &= TestDeadBlendContinuityAndZeroAlloc();
    allOk &= TestOffsetRootBoneDecouplingAndZUpScale();
    allOk &= TestPelvisSpringDamperAndFootRoll();
    if (!allOk) {
        std::cerr << "KiteM64BlendStackAndChooserTests: FAILED\n";
        return 1;
    }
    std::cout << "KiteM64BlendStackAndChooserTests: ALL PASS\n";
    return 0;
}
