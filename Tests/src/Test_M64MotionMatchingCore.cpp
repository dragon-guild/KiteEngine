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
#include <Kite/CompiledControllerProgram.hpp>
#include <Kite/MemoryTelemetry.hpp>
#include <Kite/MirrorDataTable.hpp>
#include <Kite/PoseHistory.hpp>
#include <Kite/PoseSearchDatabase.hpp>
#include <Kite/PoseSearchSchema.hpp>
#include <Kite/Skeleton.hpp>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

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
            const auto base = std::filesystem::temp_directory_path() / "KiteEngineM64Tests";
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

    Kite::Bone MakeBone(const std::string& name, int parentId, const glm::vec3& localPos,
                        const glm::quat& localRot = glm::quat(1.0f, 0.0f, 0.0f, 0.0f)) {
        Kite::Bone b;
        b.Name = name;
        b.ParentID = parentId;
        b.LocalTransform = glm::translate(glm::mat4(1.0f), localPos) * glm::mat4_cast(glm::normalize(localRot));
        b.HasExplicitBindTRS = true;
        b.BindTranslation = localPos;
        b.BindRotation = glm::normalize(localRot);
        b.BindScale = glm::vec3(1.0f);
        return b;
    }

    Kite::SkeletonDefinition MakeHumanoidDef() {
        std::vector<Kite::Bone> bones = {
            MakeBone("root", -1, glm::vec3(0.0f, 0.0f, 0.0f)),
            MakeBone("pelvis", 0, glm::vec3(0.0f, 0.95f, 0.0f)),
            MakeBone("spine_01", 1, glm::vec3(0.0f, 0.30f, 0.0f)),
            MakeBone("thigh_l", 1, glm::vec3(-0.12f, -0.05f, 0.0f)),
            MakeBone("calf_l", 3, glm::vec3(0.0f, -0.42f, 0.0f)),
            MakeBone("foot_l", 4, glm::vec3(0.0f, -0.42f, 0.0f)),
            MakeBone("thigh_r", 1, glm::vec3(0.12f, -0.05f, 0.0f)),
            MakeBone("calf_r", 6, glm::vec3(0.0f, -0.42f, 0.0f)),
            MakeBone("foot_r", 7, glm::vec3(0.0f, -0.42f, 0.0f)),
            MakeBone("upperarm_l", 2, glm::vec3(-0.20f, 0.25f, 0.0f)),
            MakeBone("upperarm_r", 2, glm::vec3(0.20f, 0.25f, 0.0f))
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
        def.Name = "M64Humanoid";
        def.Bones = std::move(bones);
        def.CompatibilitySignature = Kite::SkeletonDefinition::ComputeSignature(def.Bones);
        return def;
    }

    template<typename PosFn>
    std::shared_ptr<Kite::AnimationClip> MakeVelocityProfileClip(
        const std::string& name,
        const Kite::Skeleton& rig,
        float duration,
        float fps,
        PosFn&& rootPosAt,
        bool swingLeftLeg = false,
        float footOffsetX = 0.0f) {
        auto clip = std::make_shared<Kite::AnimationClip>(name, duration, fps);
        Kite::RootMotionConfig rm;
        rm.Mode = Kite::RootMotionMode::RootBone;
        rm.ExtractTranslationX = true;
        rm.ExtractTranslationZ = true;
        rm.ExtractYaw = true;
        clip->SetRootMotion(rm);

        const uint32_t frames = static_cast<uint32_t>(std::round(duration * fps)) + 1u;
        Kite::AnimationChannel rootCh;
        rootCh.BoneName = "root";
        rootCh.BoneIndex = 0;

        Kite::AnimationChannel thighLCh;
        thighLCh.BoneName = "thigh_l";
        thighLCh.BoneIndex = 3;

        Kite::AnimationChannel thighRCh;
        thighRCh.BoneName = "thigh_r";
        thighRCh.BoneIndex = 6;

        Kite::AnimationChannel pelCh;
        pelCh.BoneName = "pelvis";
        pelCh.BoneIndex = 1;

        for (uint32_t i = 0; i < frames; ++i) {
            const float t = std::min(duration, static_cast<float>(i) / fps);
            rootCh.Positions.push_back({ t, rootPosAt(t) });
            rootCh.Rotations.push_back({ t, glm::quat(1.0f, 0.0f, 0.0f, 0.0f) });
            pelCh.Positions.push_back({ t, glm::vec3(footOffsetX, 0.95f, 0.0f) });
            if (swingLeftLeg) {
                thighLCh.Rotations.push_back({ t, glm::angleAxis(0.6f, glm::vec3(1.0f, 0.0f, 0.0f)) });
                thighRCh.Rotations.push_back({ t, glm::angleAxis(-0.2f, glm::vec3(1.0f, 0.0f, 0.0f)) });
            }
        }
        std::vector<Kite::AnimationChannel> chs;
        chs.push_back(std::move(rootCh));
        chs.push_back(std::move(pelCh));
        if (swingLeftLeg) {
            chs.push_back(std::move(thighLCh));
            chs.push_back(std::move(thighRCh));
        }
        std::vector<std::string> errs;
        clip->ReplaceChannels(std::move(chs), &rig, &errs);
        return clip;
    }

    bool TestPoseSearchSchemaRoundTrip() {
        std::cout << "[M64-A1.2] Running TestPoseSearchSchemaRoundTrip...\n";
        bool ok = true;
        ScopedTempDir tmp("Schema");

        auto schema = Kite::PoseSearchSchemaDefinition::CreateDefaultPastFutureSchema("pelvis", "foot_l", "foot_r");
        schema.SkeletonRef = "Rig.kiteasset";
        ok &= Check(schema.Validate(), "Default Past+Future schema validates");
        ok &= Check(schema.ComputeTotalFeatureDim() == 35u, "Default Past+Future schema has 35 dims");

        const auto path = (tmp.Root / "Schema.kiteasset").string();
        std::string err;
        ok &= Check(Kite::AnimationAssetCodec::SavePoseSearchSchema(path, schema, &err),
                    ("SavePoseSearchSchema succeeds: " + err).c_str());

        Kite::PoseSearchSchemaDefinition loaded;
        ok &= Check(Kite::AnimationAssetCodec::LoadPoseSearchSchema(path, loaded, &err),
                    ("LoadPoseSearchSchema succeeds: " + err).c_str());
        ok &= Check(loaded.Channels.size() == schema.Channels.size() &&
                    loaded.ComputeTotalFeatureDim() == 35u,
                    "Text round-trip preserves schema channels and total dims");

        // KTDC PSSC round-trip.
        std::vector<uint8_t> ktdc;
        ok &= Check(schema.SerializeToKTDC(Kite::SHA256Digest{}, ktdc, &err),
                    ("PoseSearchSchema SerializeToKTDC succeeds: " + err).c_str());
        Kite::PoseSearchSchemaDefinition loadedBin;
        ok &= Check(Kite::PoseSearchSchemaDefinition::DeserializeFromKTDC(ktdc, loadedBin, &err),
                    ("PoseSearchSchema DeserializeFromKTDC succeeds: " + err).c_str());
        ok &= Check(loadedBin.Channels.size() == schema.Channels.size() &&
                    std::abs(loadedBin.Channels[0].TimeOffset - (-0.4f)) < 1e-4f,
                    "KTDC PSSC round-trip preserves negative past offsets");

        // Validation rejects duplicate offsets.
        Kite::PoseSearchSchemaDefinition bad = schema;
        bad.Channels.push_back(bad.Channels[0]);
        std::vector<std::string> badErrs;
        ok &= Check(!bad.Validate(&badErrs) && !badErrs.empty(),
                    "Validation rejects duplicate trajectory TimeOffset");
        return ok;
    }

    bool TestPastFutureDisambiguation() {
        std::cout << "[M64-A1.2] Running TestPastFutureDisambiguation...\n";
        bool ok = true;

        const auto rigDef = MakeHumanoidDef();
        auto rig = Kite::BuildAnimationSkeleton(rigDef);
        ok &= Check(rig != nullptr, "Build M64 humanoid rig");

        // 4 clips with distinct Past+Future velocity signatures:
        // 0: Start (v=0 before t=0.5s, accelerates smoothly to v=3 m/s)
        // 1: Loop  (constant v=3 m/s)
        // 2: Stop  (v=3 m/s until t=0.5s, decelerates smoothly to v=0)
        // 3: Pivot (+3 m/s until t=0.5s, reverses to -3 m/s)
        constexpr float dur = 1.6f;
        constexpr float fps = 30.0f;
        auto clipStart = MakeVelocityProfileClip("Start", *rig, dur, fps, [](float t) {
            const float z = (t < 0.5f) ? 0.0f : (3.0f * (t - 0.5f));
            return glm::vec3(0.0f, 0.0f, z);
        });
        auto clipLoop = MakeVelocityProfileClip("Loop", *rig, dur, fps, [](float t) {
            return glm::vec3(0.0f, 0.0f, 3.0f * t);
        });
        auto clipStop = MakeVelocityProfileClip("Stop", *rig, dur, fps, [](float t) {
            const float z = (t < 0.5f) ? (3.0f * t) : (3.0f * 0.5f);
            return glm::vec3(0.0f, 0.0f, z);
        });
        auto clipPivot = MakeVelocityProfileClip("Pivot", *rig, dur, fps, [](float t) {
            const float z = (t < 0.5f) ? (3.0f * t) : (3.0f * 0.5f - 3.0f * (t - 0.5f));
            return glm::vec3(0.0f, 0.0f, z);
        });

        auto schema = Kite::PoseSearchSchemaDefinition::CreateDefaultPastFutureSchema("pelvis", "foot_l", "foot_r");
        Kite::PoseSearchDatabaseDefinition dbDef;
        dbDef.Id = Kite::GenerateAnimationId();
        dbDef.Name = "PastFutureDB";
        dbDef.SkeletonRef = "Rig.kiteasset";
        dbDef.CompatibilitySignature = rigDef.CompatibilitySignature;
        dbDef.SampleRate = 30.0f;
        dbDef.ClipRefs = { "Start.kiteasset", "Loop.kiteasset", "Stop.kiteasset", "Pivot.kiteasset" };

        std::shared_ptr<Kite::PoseSearchDatabase> db;
        std::string err;
        ok &= Check(Kite::PoseSearchDatabase::BuildFromClipsWithSchema(
                        dbDef, schema, *rig, { clipStart, clipLoop, clipStop, clipPivot }, db, &err) && db,
                    ("BuildFromClipsWithSchema succeeds: " + err).c_str());
        if (!db) return false;

        auto makeTrajQuery = [&](float pastVelZ, float futVelZ) {
            Kite::PoseSearchQuery q{};
            q.UsePoseFeatures = false;
            q.HasPastTrajectory = true;
            q.PastTrajectoryCount = 2u;
            q.PastTrajectoryOffsets[0] = -0.4f;
            q.PastTrajectoryOffsets[1] = -0.2f;
            q.PastTrajectoryPosXZ[0] = glm::vec2(0.0f, pastVelZ * -0.4f);
            q.PastTrajectoryPosXZ[1] = glm::vec2(0.0f, pastVelZ * -0.2f);
            q.PastTrajectoryFacingXZ[0] = glm::vec2(0.0f, 1.0f);
            q.PastTrajectoryFacingXZ[1] = glm::vec2(0.0f, 1.0f);

            q.FutureTrajectoryCount = 3u;
            q.FutureTrajectoryOffsets[0] = 0.2f;
            q.FutureTrajectoryOffsets[1] = 0.4f;
            q.FutureTrajectoryOffsets[2] = 0.8f;
            q.FutureTrajectoryPosXZ[0] = glm::vec2(0.0f, futVelZ * 0.2f);
            q.FutureTrajectoryPosXZ[1] = glm::vec2(0.0f, futVelZ * 0.4f);
            q.FutureTrajectoryPosXZ[2] = glm::vec2(0.0f, futVelZ * 0.8f);
            q.FutureTrajectoryFacingXZ[0] = glm::vec2(0.0f, 1.0f);
            q.FutureTrajectoryFacingXZ[1] = glm::vec2(0.0f, 1.0f);
            q.FutureTrajectoryFacingXZ[2] = glm::vec2(0.0f, 1.0f);
            return q;
        };

        const auto rStart = db->Query(makeTrajQuery(0.0f, 3.0f));
        const auto rLoop  = db->Query(makeTrajQuery(3.0f, 3.0f));
        const auto rStop  = db->Query(makeTrajQuery(3.0f, 0.0f));
        const auto rPivot = db->Query(makeTrajQuery(3.0f, -3.0f));

        ok &= Check(rStart.Valid && rStart.ClipIndex == 0u, "Past=0,Future=+3 selects Start (clip 0)");
        ok &= Check(rLoop.Valid  && rLoop.ClipIndex  == 1u, "Past=+3,Future=+3 selects Loop (clip 1)");
        ok &= Check(rStop.Valid  && rStop.ClipIndex  == 2u, "Past=+3,Future=0 selects Stop (clip 2)");
        ok &= Check(rPivot.Valid && rPivot.ClipIndex == 3u, "Past=+3,Future=-3 selects Pivot (clip 3)");

        // KD-tree vs linear parity across all 4 queries.
        for (const auto& [pastV, futV] : std::vector<std::pair<float, float>>{ {0,3},{3,3},{3,0},{3,-3} }) {
            const auto q = makeTrajQuery(pastV, futV);
            const auto kd = db->Query(q, 1u, 0.5f);
            const auto ln = db->QueryLinear(q, 1u, 0.5f);
            ok &= Check(kd.Valid && ln.Valid && std::abs(kd.Cost - ln.Cost) < 1e-4f,
                        "KD-tree matches QueryLinear on Past+Future schema");
        }
        return ok;
    }

    bool TestPoseHistoryNode() {
        std::cout << "[M64-A1.2] Running TestPoseHistoryNode...\n";
        bool ok = true;

        const auto rigDef = MakeHumanoidDef();
        auto rig = Kite::BuildAnimationSkeleton(rigDef);
        auto idleClip = MakeVelocityProfileClip("Idle", *rig, 1.0f, 30.0f, [](float) { return glm::vec3(0.0f); });

        Kite::AnimatorControllerDefinition ctrlDef;
        ctrlDef.SchemaVersion = 1u;
        ctrlDef.Id = Kite::GenerateAnimationId();
        ctrlDef.Name = "PoseHistoryCtrl";
        ctrlDef.CompatibilitySignature = rigDef.CompatibilitySignature;

        Kite::StateDefinition st;
        st.Id = "st-idle";
        st.Name = "Idle";
        st.NodeType = Kite::AnimationNodeType::Clip;
        st.MotionAssetRef = "Idle.kiteasset";
        st.Loop = true;
        ctrlDef.States.push_back(st);
        ctrlDef.EntryStateId = st.Id;

        Kite::PoseGraphNodeDefinition smNode{ "pg-sm", "StateMachine", "StateMachine" };
        Kite::PoseGraphNodeDefinition histNode{ "pg-hist", "History", "RecordPoseHistory" };
        histNode.CaseRefs = { "pelvis", "foot_l", "foot_r" };
        Kite::PoseGraphNodeDefinition outNode{ "pg-out", "OutputPose", "OutputPose" };
        ctrlDef.PoseGraphNodes = { smNode, histNode, outNode };
        ctrlDef.PoseGraphLinks = {
            { "lk-1", "pg-sm", "pg-hist", "Input" },
            { "lk-2", "pg-hist", "pg-out", "Input" }
        };

        std::unordered_map<std::string, std::shared_ptr<const Kite::AnimationClip>> clips{
            { "Idle.kiteasset", idleClip }
        };
        std::string err;
        auto prog = Kite::CompiledControllerProgram::Compile(ctrlDef, rig, clips, &err);
        ok &= Check(prog != nullptr, ("Compile PoseHistory controller: " + err).c_str());
        if (!prog) return false;

        Kite::AnimatorInstanceState inst;
        inst.Initialize(prog);

        // Move actor forward along +Z at 2.0 m/s for 2.0s (120 ticks @ 60 Hz).
        constexpr float dt = 1.0f / 60.0f;
        for (int i = 0; i < 120; ++i) {
            const float t = static_cast<float>(i) * dt;
            inst.SetActorWorldTransform(glm::vec3(0.0f, 0.0f, 2.0f * t), glm::vec2(0.0f, 1.0f));
            inst.StepFixed(dt);
        }

        const auto& hist = inst.GetPoseHistory();
        ok &= Check(hist.IsConfigured() && hist.GetSampleCount() >= 30u,
                    "PoseHistory ring buffer recorded >= 30 snapshots");

        auto schema = Kite::PoseSearchSchemaDefinition::CreateDefaultPastFutureSchema("pelvis", "foot_l", "foot_r");
        Kite::PoseSearchQuery q{};
        ok &= Check(inst.BuildMotionMatchQueryFromHistory(schema, q),
                    "BuildMotionMatchQueryFromHistory succeeds");
        ok &= Check(q.HasPastTrajectory && q.PastTrajectoryCount == 2u,
                    "Query populated with 2 past trajectory samples");
        // At -0.4s with v = +2.0 m/s along +Z, past position in actor frame should be approx (0, -0.8).
        ok &= Check(std::abs(q.PastTrajectoryPosXZ[0].y - (-0.8f)) < 0.15f,
                    "Past trajectory position at -0.4s matches -0.8m displacement");
        ok &= Check(std::abs(q.PelvisVel.z - 2.0f) < 0.25f,
                    "PoseHistory pelvis velocity matches ~2.0 m/s forward speed");

        // Verify PoseHistory smooths/clamps single-frame discontinuous position spikes.
        Kite::PoseHistoryBuffer spikeHist;
        const std::vector<std::string> trackedBones{ "pelvis" };
        spikeHist.Configure(*rig, trackedBones, 1.0f, 30.0f);
        std::vector<size_t> evalOrder;
        rig->BuildEvaluationOrder(evalOrder);
        std::vector<glm::mat4> scratch(rig->GetBoneCount(), glm::mat4(1.0f));
        Kite::AnimationPose p(rig->GetBoneCount());
        p.InitFromSkeletonBindPose(*rig);
        for (int s = 0; s < 5; ++s) {
            spikeHist.Record(static_cast<double>(s) * (1.0 / 30.0), p, *rig, evalOrder,
                             glm::vec3(0.0f), glm::vec2(0.0f, 1.0f), scratch);
        }
        p.Transforms[1].Translation += glm::vec3(0.0f, 0.0f, 2.0f); // 60 m/s 1-frame spike
        spikeHist.Record(5.0 / 30.0, p, *rig, evalOrder, glm::vec3(0.0f), glm::vec2(0.0f, 1.0f), scratch);
        glm::vec3 bp(0.0f), bv(0.0f);
        glm::vec2 bh(0.0f, 1.0f);
        ok &= Check(spikeHist.SampleBonePosAndVel(0u, bp, bv, bh) && glm::length(bv) <= 12.01f,
                    "PoseHistory clamps/smooths discontinuous velocity spikes to <= 12 m/s");
        return ok;
    }

    bool TestPoseSearchWindowAndMirrorAndKTDCV2() {
        std::cout << "[M64-A1.2] Running TestPoseSearchWindowAndMirrorAndKTDCV2...\n";
        bool ok = true;
        ScopedTempDir tmp("WindowMirror");

        const auto rigDef = MakeHumanoidDef();
        auto rig = Kite::BuildAnimationSkeleton(rigDef);
        ok &= Check(rig != nullptr, "Build rig for mirror/window test");

        // Auto-generate mirror pairs and verify L<->R symmetry & involution.
        auto mirDef = Kite::MirrorDataTable::AutoGeneratePairs(*rig, Kite::MirrorAxis::X, "HumanoidMirror");
        ok &= Check(mirDef.BonePairs.size() >= 4u, "AutoGeneratePairs finds >= 4 L/R humanoid pairs");

        const auto mirPath = (tmp.Root / "Mirror.kiteasset").string();
        std::string err;
        ok &= Check(Kite::AnimationAssetCodec::SaveMirrorDataTable(mirPath, mirDef, &err),
                    ("SaveMirrorDataTable succeeds: " + err).c_str());
        Kite::MirrorDataTableDefinition loadedMir;
        ok &= Check(Kite::AnimationAssetCodec::LoadMirrorDataTable(mirPath, loadedMir, &err),
                    ("LoadMirrorDataTable succeeds: " + err).c_str());

        auto mirTable = Kite::MirrorDataTable::Compile(loadedMir, *rig, &err);
        ok &= Check(mirTable != nullptr, ("Compile MirrorDataTable succeeds: " + err).c_str());
        if (!mirTable) return false;

        Kite::AnimationPose srcPose(rig->GetBoneCount());
        srcPose.InitFromSkeletonBindPose(*rig);
        srcPose.Transforms[3].Rotation = glm::normalize(glm::angleAxis(0.55f, glm::vec3(1.0f, 0.2f, 0.0f))); // thigh_l
        srcPose.Transforms[9].Rotation = glm::normalize(glm::angleAxis(-0.40f, glm::vec3(0.0f, 0.0f, 1.0f))); // upperarm_l
        Kite::AnimationPose mir1(rig->GetBoneCount()), mir2(rig->GetBoneCount());
        mirTable->MirrorPose(srcPose, mir1);
        mirTable->MirrorPose(mir1, mir2);

        float maxInvErr = 0.0f;
        for (size_t b = 0; b < rig->GetBoneCount(); ++b) {
            const float posErr = glm::length(mir2.Transforms[b].Translation - srcPose.Transforms[b].Translation);
            const float rotDot = std::abs(glm::dot(glm::normalize(mir2.Transforms[b].Rotation),
                                                   glm::normalize(srcPose.Transforms[b].Rotation)));
            maxInvErr = std::max(maxInvErr, std::max(posErr, 1.0f - std::min(1.0f, rotDot)));
        }
        ok &= Check(maxInvErr < 1e-4f, "MirrorDataTable satisfies exact involution Mirror(Mirror(p)) == p");

        // PoseSearchWindow: BlockTransition prevents jumping into [0.0, 0.5] of clip 0.
        auto clipA = MakeVelocityProfileClip("ClipA", *rig, 1.0f, 30.0f, [](float t) { return glm::vec3(0.0f, 0.0f, 2.0f * t); }, true);
        clipA->SetPoseSearchWindows({
            { "w-block", Kite::PoseSearchWindowKind::BlockTransition, 0.0f, 0.6f, 0.0f, "NoCut" }
        });
        auto clipB = MakeVelocityProfileClip("ClipB", *rig, 1.0f, 30.0f, [](float t) { return glm::vec3(0.0f, 0.0f, 2.0f * t); }, false);

        // Also test text round-trip of PoseSearchWindow on AnimationClipDefinition.
        Kite::AnimationClipDefinition clipDef;
        clipDef.SchemaVersion = 1u;
        clipDef.Id = Kite::GenerateAnimationId();
        clipDef.Name = "WindowTestClip";
        clipDef.Duration = 1.0f;
        clipDef.FrameRate = 30.0f;
        clipDef.PoseSearchWindows = {
            { "w-1", Kite::PoseSearchWindowKind::BlockTransition, 0.1f, 0.4f, 0.0f, "Plant" },
            { "w-2", Kite::PoseSearchWindowKind::ModifyCost, 0.5f, 0.8f, -0.5f, "Prefer" }
        };
        const auto clipPath = (tmp.Root / "WinClip.kiteasset").string();
        ok &= Check(Kite::AnimationAssetCodec::SaveAnimationClipInline(clipPath, clipDef, &err),
                    ("SaveAnimationClipInline with PoseSearchWindows: " + err).c_str());
        Kite::AnimationClipDefinition loadedClipDef;
        ok &= Check(Kite::AnimationAssetCodec::LoadAnimationClip(clipPath, loadedClipDef, &err) &&
                    loadedClipDef.PoseSearchWindows.size() == 2u &&
                    loadedClipDef.PoseSearchWindows[1].Kind == Kite::PoseSearchWindowKind::ModifyCost &&
                    std::abs(loadedClipDef.PoseSearchWindows[1].CostBias - (-0.5f)) < 1e-4f,
                    "AnimationClip PoseSearchWindows round-trip cleanly");

        // Build KTDC POSE v2 database with MirrorPolicy::Both and verify RAII memory accounting.
        auto schema = Kite::PoseSearchSchemaDefinition::CreateDefaultPastFutureSchema("pelvis", "foot_l", "foot_r");
        Kite::PoseSearchDatabaseDefinition dbDef;
        dbDef.Id = Kite::GenerateAnimationId();
        dbDef.Name = "V2MirroredDB";
        dbDef.SkeletonRef = "Rig.kiteasset";
        dbDef.MirrorDataTableRef = "Mirror.kiteasset";
        dbDef.CompatibilitySignature = rigDef.CompatibilitySignature;
        dbDef.SampleRate = 30.0f;
        dbDef.ClipRefs = { "ClipA.kiteasset", "ClipB.kiteasset" };
        dbDef.ClipMetadata = {
            { 0.0f, Kite::PoseSearchMirrorPolicy::Both, Kite::PoseSearchLoopOverride::Auto, { "Locomotion" } },
            { 0.5f, Kite::PoseSearchMirrorPolicy::OriginalOnly, Kite::PoseSearchLoopOverride::Auto, {} }
        };

        Kite::MemoryTelemetryRegistry::Get().ResetForTests();
        {
            std::shared_ptr<Kite::PoseSearchDatabase> db;
            ok &= Check(Kite::PoseSearchDatabase::BuildFromClipsWithSchema(
                            dbDef, schema, *rig, { clipA, clipB }, db, &err, mirTable.get()) && db,
                        ("BuildFromClipsWithSchema with MirrorDataTable: " + err).c_str());
            if (!db) return false;

            bool hasMirroredEntry = false;
            bool hasBlockedEntry = false;
            for (const auto& e : db->GetEntries()) {
                if ((e.Flags & Kite::kPoseEntryFlagMirrored) != 0u) hasMirroredEntry = true;
                if ((e.Flags & Kite::kPoseEntryFlagBlockTransition) != 0u) hasBlockedEntry = true;
            }
            ok &= Check(hasMirroredEntry, "Database contains mirrored entries");
            ok &= Check(hasBlockedEntry, "Database bakes BlockTransition window flags");

            // Serialize & deserialize KTDC POSE v2 and verify exact query parity.
            std::vector<uint8_t> ktdcV2;
            ok &= Check(db->SerializeToKTDC(Kite::SHA256Digest{}, ktdcV2, &err),
                        ("SerializeToKTDC v2 succeeds: " + err).c_str());
            std::shared_ptr<Kite::PoseSearchDatabase> dbV2;
            ok &= Check(Kite::PoseSearchDatabase::DeserializeFromKTDC(ktdcV2, dbV2, &err) && dbV2,
                        ("DeserializeFromKTDC v2 succeeds: " + err).c_str());
            if (dbV2) {
                ok &= Check(dbV2->GetFeatureDim() == 35u &&
                            dbV2->GetEntryCount() == db->GetEntryCount(),
                            "KTDC POSE v2 preserves 35 dims and entry count");
                Kite::PoseSearchQuery q{};
                q.UsePoseFeatures = false;
                const auto r1 = db->Query(q);
                const auto r2 = dbV2->Query(q);
                const auto rLin = dbV2->QueryLinear(q);
                ok &= Check(r1.Valid && r2.Valid && rLin.Valid &&
                            std::abs(r1.Cost - r2.Cost) < 1e-4f &&
                            std::abs(r2.Cost - rLin.Cost) < 1e-4f,
                            "KTDC POSE v2 matches in-memory KD-tree and QueryLinear exactly");
                // Ensure matched entry is NOT in a BlockTransition window.
                const auto& matched = dbV2->GetEntries()[r2.EntryIndex];
                ok &= Check((matched.Flags & Kite::kPoseEntryFlagBlockTransition) == 0u,
                            "Query never jumps into a BlockTransition entry");
            }
            const auto alive = Kite::MemoryTelemetryRegistry::Get().GetDomainStats(Kite::MemoryDomain::PoseSearchDatabase);
            ok &= Check(alive.CurrentBytes > 0u, "PoseSearchDatabase telemetry tracks live bytes");
        }
        const auto freed = Kite::MemoryTelemetryRegistry::Get().GetDomainStats(Kite::MemoryDomain::PoseSearchDatabase);
        ok &= Check(freed.CurrentBytes == 0u, "PoseSearchDatabase RAII frees all tracked bytes");
        return ok;
    }

} // namespace

int main() {
    bool allOk = true;
    allOk &= TestPoseSearchSchemaRoundTrip();
    allOk &= TestPastFutureDisambiguation();
    allOk &= TestPoseHistoryNode();
    allOk &= TestPoseSearchWindowAndMirrorAndKTDCV2();
    if (!allOk) {
        std::cerr << "KiteM64MotionMatchingCoreTests: FAILED\n";
        return 1;
    }
    std::cout << "KiteM64MotionMatchingCoreTests: ALL PASS\n";
    return 0;
}
