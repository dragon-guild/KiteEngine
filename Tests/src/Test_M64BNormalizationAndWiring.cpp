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
#include <Kite/AnimationComponents.hpp>
#include <Kite/AnimationResources.hpp>
#include <Kite/AssetLinter.hpp>
#include <Kite/ChooserTable.hpp>
#include <Kite/CompiledControllerProgram.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/NetworkTransport.hpp>
#include <Kite/MirrorDataTable.hpp>
#include <Kite/MotionMatchReplication.hpp>
#include <Kite/NetworkSession.hpp>
#include <Kite/PoseSearchCooker.hpp>
#include <Kite/PoseSearchDatabase.hpp>
#include <Kite/PoseSearchNormalizationSet.hpp>
#include <Kite/PoseSearchPCAPQ.hpp>
#include <Kite/PoseSearchSchema.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneReplicationManager.hpp>
#include <Kite/Skeleton.hpp>

#include <glm/gtc/quaternion.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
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

    std::shared_ptr<Skeleton> BuildTestRig() {
        SkeletonDefinition def;
        def.Id = "skel-m64b";
        def.Name = "M64B_Rig";
        Bone root; root.Name = "pelvis"; root.ParentID = -1; root.LocalTransform = glm::mat4(1.0f);
        Bone fl;   fl.Name = "foot_l";   fl.ParentID = 0;  fl.LocalTransform = glm::translate(glm::mat4(1.0f), glm::vec3(-0.15f, -0.9f, 0.0f));
        Bone fr;   fr.Name = "foot_r";   fr.ParentID = 0;  fr.LocalTransform = glm::translate(glm::mat4(1.0f), glm::vec3(0.15f, -0.9f, 0.0f));
        def.Bones = { root, fl, fr };
        def.CompatibilitySignature = SkeletonDefinition::ComputeSignature(def.Bones);
        return BuildAnimationSkeleton(def);
    }

    std::shared_ptr<AnimationClip> BuildMovingClip(const std::string& name, float speedZ, float yawRateRad, float dur = 1.0f) {
        auto clip = std::make_shared<AnimationClip>(name, dur, 30.0f);
        RootMotionConfig rm;
        rm.Mode = RootMotionMode::LocomotionBone;
        rm.LocomotionBone = "pelvis";
        rm.ExtractTranslationX = true;
        rm.ExtractTranslationZ = true;
        rm.ExtractYaw = true;
        clip->SetRootMotion(std::move(rm));

        AnimationChannel rootCh;
        rootCh.BoneName = "pelvis";
        const int frames = static_cast<int>(dur * 30.0f) + 1;
        for (int i = 0; i < frames; ++i) {
            const float t = std::min(dur, static_cast<float>(i) / 30.0f);
            const float yaw = yawRateRad * t;
            const glm::quat q = glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f));
            const glm::vec3 p(std::sin(yaw) * speedZ * t * 0.5f, 0.9f, speedZ * t);
            rootCh.Positions.push_back({ t, p });
            rootCh.Rotations.push_back({ t, q });
            rootCh.Scales.push_back({ t, glm::vec3(1.0f) });
        }
        clip->AddChannel(rootCh);
        return clip;
    }

    std::filesystem::path MakeTempDir(const char* name) {
        const auto dir = std::filesystem::temp_directory_path() / name;
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
        std::filesystem::create_directories(dir, ec);
        return dir;
    }

    std::vector<CookGraphDiagnostic> LintTempDir(const std::filesystem::path& dir) {
        const auto projPath = dir / "Test.kiteproj";
        {
            std::ofstream pf(projPath);
            pf << "Project:\n  SchemaVersion: 2\n  Name: TestMM\n  StartScene: Empty.kitescene\n  AssetDirectory: .\n";
        }
        {
            std::ofstream sf(dir / "Empty.kitescene");
            sf << "Scene: Empty\nEntities: []\n";
        }
        return AssetLinter::LintProject(projPath).Diagnostics;
    }

    void TestBlendSpaceLoaderCookerAndFacing() {
        const auto dir = MakeTempDir("kite_m64b_bs_test");
        FileSystem::SetAssetDirectory(dir);
        auto rig = BuildTestRig();
        const std::string rigSig = SkeletonDefinition::ComputeSignature(rig->GetBones());

        SkeletonDefinition skelDef;
        skelDef.Id = "skel-bs";
        skelDef.Name = "BS_Rig";
        skelDef.Bones = rig->GetBones();
        skelDef.CompatibilitySignature = rigSig;
        CHECK(AnimationAssetCodec::SaveSkeleton((dir / "Rig.kiteasset").string(), skelDef));

        PoseSearchSchemaDefinition schema = PoseSearchSchemaDefinition::CreateDefaultPastFutureSchema("pelvis", "foot_l", "foot_r");
        schema.Id = "pssc-bs";
        schema.Name = "PSS_BS";
        schema.SkeletonRef = "Rig.kiteasset";
        schema.CompatibilitySignature = rigSig;
        CHECK(AnimationAssetCodec::SavePoseSearchSchema((dir / "PSS_BS.kiteasset").string(), schema));

        // Save two turning clips to verify BlendSpace TrajectoryFacing is not hardcoded (0,1).
        auto saveClip = [&](const char* fname, float speed, float yawRate) {
            AnimationClipDefinition cd;
            cd.Id = fname;
            cd.Name = fname;
            cd.SkeletonRef = "Rig.kiteasset";
            cd.CompatibilitySignature = rigSig;
            cd.Duration = 1.0f;
            cd.FrameRate = 30.0f;
            AnimationChannel ch;
            ch.BoneName = "pelvis";
            for (int i = 0; i <= 30; ++i) {
                const float t = static_cast<float>(i) / 30.0f;
                const float yaw = yawRate * t;
                ch.Positions.push_back({ t, glm::vec3(0.0f, 0.9f, speed * t) });
                ch.Rotations.push_back({ t, glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f)) });
                ch.Scales.push_back({ t, glm::vec3(1.0f) });
            }
            cd.Channels.push_back(std::move(ch));
            CHECK(AnimationAssetCodec::SaveAnimationClipInline((dir / fname).string(), cd));
        };
        saveClip("TurnL.kiteasset", 2.0f, 1.1f);
        saveClip("TurnR.kiteasset", 2.0f, -1.1f);

        PoseSearchDatabaseDefinition dbDef;
        dbDef.Id = "psdb-bs";
        dbDef.Name = "PSDB_BS";
        dbDef.SkeletonRef = "Rig.kiteasset";
        dbDef.SchemaRef = "PSS_BS.kiteasset";
        dbDef.CompatibilitySignature = rigSig;
        dbDef.SampleRate = 15.0f;
        PoseSearchBlendSpaceDef bs;
        bs.Name = "TurnBS";
        bs.Is2D = false;
        bs.GridSamplesX = 3u;
        bs.MinX = -1.0f;
        bs.MaxX = 1.0f;
        bs.Points.push_back({ -1.0f, 0.0f, "TurnL.kiteasset" });
        bs.Points.push_back({  1.0f, 0.0f, "TurnR.kiteasset" });
        dbDef.BlendSpaces.push_back(bs);
        CHECK(AnimationAssetCodec::SavePoseSearchDatabase((dir / "PSDB_BS.kiteasset").string(), dbDef));

        // 1. Runtime loader loads BlendSpace entries.
        std::string err;
        auto loadedDb = LoadPoseSearchDatabaseResource("PSDB_BS.kiteasset", rig, "", &err);
        CHECK(loadedDb != nullptr);
        if (loadedDb) {
            CHECK(loadedDb->GetBlendSpaceCount() == 1u);
            CHECK(loadedDb->GetEntryCount() > 0u);
            bool anyBlendSpaceEntry = false;
            for (const auto& e : loadedDb->GetEntries()) {
                if ((e.Flags & kPoseEntryFlagBlendSpace) != 0u) { anyBlendSpaceEntry = true; break; }
            }
            CHECK(anyBlendSpaceEntry);
        }

        // 2. Cooker bakes BlendSpace entries & BSPR section into KTDC POSE.
        std::vector<uint8_t> ktdcBytes;
        const SHA256Digest key = PoseSearchCooker::ComputePoseSearchProductKey(1u, "PSDB_BS.kiteasset", {}, {});
        CHECK(PoseSearchCooker::CookPoseSearchDatabaseBinary(dir / "PSDB_BS.kiteasset", key, ktdcBytes, err));
        std::shared_ptr<PoseSearchDatabase> cookedDb;
        CHECK(PoseSearchDatabase::DeserializeFromKTDC(ktdcBytes, cookedDb, &err) && cookedDb != nullptr);
        if (cookedDb) {
            CHECK(cookedDb->GetEntryCount() == (loadedDb ? loadedDb->GetEntryCount() : 0u));
            PoseSearchQuery q{};
            q.UsePoseFeatures = false;
            q.FutureTrajectoryCount = 1u;
            q.FutureTrajectoryOffsets[0] = 0.4f;
            q.FutureTrajectoryPosXZ[0] = glm::vec2(0.0f, 0.8f);
            q.FutureTrajectoryFacingXZ[0] = glm::vec2(0.45f, 0.89f);
            const PoseSearchResult r = cookedDb->Query(q);
            CHECK(r.Valid && r.IsBlendSpace);
            // Verify non-trivial variance across facing feature dims (not hardcoded (0,1)).
            std::array<double, kMaxPoseSearchFeatureDim> means{}, vars{};
            uint64_t cnt = 0u;
            CHECK(cookedDb->ExtractRawMeanAndVariance(means, vars, cnt));
            uint32_t off = 0u;
            bool facingHasVariance = false;
            for (const auto& ch : cookedDb->GetSchema().Channels) {
                if (ch.Kind == PoseSearchChannelKind::TrajectoryFacing && ch.TimeOffset > 0.0f) {
                    if (vars[off] > 1e-4) facingHasVariance = true;
                }
                off += ch.GetDimCount();
            }
            CHECK(facingHasVariance);
        }

        // 3. AssetLinter A020 catches invalid BlendSpace DB (missing clip, empty points, zero grid).
        PoseSearchDatabaseDefinition badDef = dbDef;
        badDef.Id = "psdb-bad-bs";
        badDef.Name = "PSDB_BadBS";
        badDef.BlendSpaces[0].GridSamplesX = 0u;
        badDef.BlendSpaces[0].Points[0].ClipRef = "DoesNotExist.kiteasset";
        CHECK(AnimationAssetCodec::SavePoseSearchDatabase((dir / "PSDB_BadBS.kiteasset").string(), badDef));
        std::vector<CookGraphDiagnostic> diags = LintTempDir(dir);
        bool sawA020 = false;
        for (const auto& d : diags) {
            if (d.Code == "A020") { sawA020 = true; break; }
        }
        CHECK(sawA020);
    }

    void TestPCAPQMirrorParity() {
        auto rig = BuildTestRig();
        const std::string rigSig = SkeletonDefinition::ComputeSignature(rig->GetBones());
        auto clip = BuildMovingClip("ArcClip", 3.0f, 0.6f, 1.0f);

        MirrorDataTableDefinition mDef;
        mDef.Id = "mdt-test";
        mDef.Name = "MDT_Test";
        mDef.SkeletonRef = "inline";
        mDef.CompatibilitySignature = rigSig;
        mDef.Axis = MirrorAxis::X;
        mDef.BonePairs = { { "foot_l", "foot_r" } };
        auto mirror = MirrorDataTable::Compile(mDef, *rig);
        CHECK(mirror != nullptr);

        PoseSearchSchemaDefinition schema = PoseSearchSchemaDefinition::CreateDefaultPastFutureSchema("pelvis", "foot_l", "foot_r");
        PoseSearchDatabaseDefinition def;
        def.Id = "psdb-mir";
        def.Name = "PSDB_Mir";
        def.SkeletonRef = "inline";
        def.CompatibilitySignature = rigSig;
        def.SampleRate = 20.0f;
        def.ContinuingPoseBias = -20.0f;
        def.ClipRefs = { "ArcClip" };
        def.ClipMetadata = { PoseSearchClipMetadata{ 0.0f, PoseSearchMirrorPolicy::Both, PoseSearchLoopOverride::ForceLoop, {} } };

        std::shared_ptr<PoseSearchDatabase> db;
        std::string err;
        CHECK(PoseSearchDatabase::BuildFromClipsWithSchema(def, schema, *rig, { clip }, db, &err, mirror.get()));
        if (!db) return;

        PoseSearchQuery q{};
        q.UsePoseFeatures = false;
        q.FutureTrajectoryCount = 3u;
        q.FutureTrajectoryOffsets = { 0.2f, 0.4f, 0.8f };
        q.FutureTrajectoryPosXZ[0] = glm::vec2(0.0f, 0.6f);
        q.FutureTrajectoryPosXZ[1] = glm::vec2(0.0f, 1.2f);
        q.FutureTrajectoryPosXZ[2] = glm::vec2(0.0f, 2.4f);
        q.FutureTrajectoryFacingXZ[0] = glm::vec2(0.0f, 1.0f);
        q.FutureTrajectoryFacingXZ[1] = glm::vec2(0.0f, 1.0f);
        q.FutureTrajectoryFacingXZ[2] = glm::vec2(0.0f, 1.0f);

        const PoseSearchResult kdMir = db->Query(q, 0u, 0.2f, nullptr, true);
        const PoseSearchResult kdOrig = db->Query(q, 0u, 0.2f, nullptr, false);
        CHECK(kdMir.Valid && kdMir.Mirrored);
        CHECK(kdOrig.Valid && !kdOrig.Mirrored);

        CHECK(db->BuildPCAPQIndex(&err));
        const PoseSearchResult pqMir = db->Query(q, 0u, 0.2f, nullptr, true);
        const PoseSearchResult pqOrig = db->Query(q, 0u, 0.2f, nullptr, false);
        CHECK(pqMir.Valid && pqMir.Mirrored);
        CHECK(pqOrig.Valid && !pqOrig.Mirrored);
    }

    void TestNormalizationSetAndMultiDBChooser() {
        const auto dir = MakeTempDir("kite_m64b_nset_test");
        FileSystem::SetAssetDirectory(dir);
        auto rig = BuildTestRig();
        const std::string rigSig = SkeletonDefinition::ComputeSignature(rig->GetBones());

        SkeletonDefinition skelDef;
        skelDef.Id = "skel-ns";
        skelDef.Name = "NS_Rig";
        skelDef.Bones = rig->GetBones();
        skelDef.CompatibilitySignature = rigSig;
        CHECK(AnimationAssetCodec::SaveSkeleton((dir / "Rig.kiteasset").string(), skelDef));

        PoseSearchSchemaDefinition schema = PoseSearchSchemaDefinition::CreateDefaultPastFutureSchema("pelvis", "foot_l", "foot_r");
        schema.Id = "pssc-ns";
        schema.Name = "PSS_NS";
        schema.SkeletonRef = "Rig.kiteasset";
        schema.CompatibilitySignature = rigSig;
        CHECK(AnimationAssetCodec::SavePoseSearchSchema((dir / "PSS_NS.kiteasset").string(), schema));

        auto saveClip = [&](const char* fname, float speedZ) {
            AnimationClipDefinition cd;
            cd.Id = fname; cd.Name = fname; cd.SkeletonRef = "Rig.kiteasset";
            cd.CompatibilitySignature = rigSig; cd.Duration = 1.0f; cd.FrameRate = 30.0f;
            AnimationChannel ch; ch.BoneName = "pelvis";
            for (int i = 0; i <= 30; ++i) {
                const float t = static_cast<float>(i) / 30.0f;
                ch.Positions.push_back({ t, glm::vec3(0.0f, 0.9f, speedZ * t) });
                ch.Rotations.push_back({ t, glm::quat(1.0f, 0.0f, 0.0f, 0.0f) });
                ch.Scales.push_back({ t, glm::vec3(1.0f) });
            }
            cd.Channels.push_back(std::move(ch));
            CHECK(AnimationAssetCodec::SaveAnimationClipInline((dir / fname).string(), cd));
        };
        saveClip("Slow.kiteasset", 1.2f);
        saveClip("Fast.kiteasset", 5.5f);

        auto saveDb = [&](const char* fname, const char* id, const char* clipFile) {
            PoseSearchDatabaseDefinition d;
            d.Id = id; d.Name = id; d.SkeletonRef = "Rig.kiteasset";
            d.SchemaRef = "PSS_NS.kiteasset";
            d.NormalizationSetRef = "PSNS_Test.kiteasset";
            d.CompatibilitySignature = rigSig;
            d.SampleRate = 15.0f;
            d.ClipRefs = { clipFile };
            CHECK(AnimationAssetCodec::SavePoseSearchDatabase((dir / fname).string(), d));
        };
        saveDb("DB_Slow.kiteasset", "DB_Slow", "Slow.kiteasset");
        saveDb("DB_Fast.kiteasset", "DB_Fast", "Fast.kiteasset");

        PoseSearchNormalizationSetDefinition nDef;
        nDef.Id = "psns-test";
        nDef.Name = "PSNS_Test";
        nDef.SkeletonRef = "Rig.kiteasset";
        nDef.SchemaRef = "PSS_NS.kiteasset";
        nDef.CompatibilitySignature = rigSig;
        nDef.DatabaseRefs = { "DB_Slow.kiteasset", "DB_Fast.kiteasset" };
        CHECK(AnimationAssetCodec::SavePoseSearchNormalizationSet((dir / "PSNS_Test.kiteasset").string(), nDef));

        // Verify shared stats and KTDC PSNS round-trip.
        std::string err;
        auto dbSlow = LoadPoseSearchDatabaseResource("DB_Slow.kiteasset", rig, "", &err);
        auto dbFast = LoadPoseSearchDatabaseResource("DB_Fast.kiteasset", rig, "", &err);
        CHECK(dbSlow && dbFast);
        if (dbSlow && dbFast) {
            for (uint32_t d = 0u; d < dbSlow->GetFeatureDim(); ++d) {
                CHECK(std::abs(dbSlow->GetFeatureMeans()[d] - dbFast->GetFeatureMeans()[d]) < 1e-5f);
                CHECK(std::abs(dbSlow->GetFeatureInvStdWeight()[d] - dbFast->GetFeatureInvStdWeight()[d]) < 1e-5f);
            }
        }
        std::vector<uint8_t> psnsBytes;
        CHECK(PoseSearchCooker::CookPoseSearchNormalizationSetBinary(dir / "PSNS_Test.kiteasset", {}, psnsBytes, err));
        std::shared_ptr<PoseSearchNormalizationSet> rtSet;
        CHECK(PoseSearchNormalizationSet::DeserializeFromKTDC(psnsBytes, rtSet, &err) && rtSet != nullptr);
        if (rtSet) {
            CHECK(rtSet->GetDatabaseRefs().size() == 2u);
            CHECK(rtSet->GetStats().TotalSampleCount > 0u);
        }

        // Verify ChooserTable::EvaluateMulti + KTDC MSEL round-trip.
        ChooserTableDefinition cDef;
        cDef.Id = "cht-multi";
        cDef.Name = "CHT_Multi";
        cDef.MultiSelect = true;
        cDef.Columns = { { "Active", ChooserColumnKind::Bool } };
        cDef.Rows = {
            { "Slow", 20, ChooserResultKind::PoseSearchDatabase, "DB_Slow.kiteasset", {}, { { ChooserCellMatchOp::Equal, true } }, 0.0f },
            { "Fast", 10, ChooserResultKind::PoseSearchDatabase, "DB_Fast.kiteasset", {}, { { ChooserCellMatchOp::Equal, true } }, 0.0f }
        };
        auto cTable = ChooserTable::Compile(cDef, &err);
        CHECK(cTable != nullptr);
        if (cTable) {
            std::vector<uint8_t> cBytes;
            CHECK(cTable->SerializeToKTDC({}, cBytes, &err));
            std::shared_ptr<ChooserTable> cRt;
            CHECK(ChooserTable::DeserializeFromKTDC(cBytes, cRt, &err) && cRt != nullptr);
            CHECK(cRt->GetDefinition().MultiSelect);
            ChooserEvalContext ctx;
            ctx.SetBool("Active", true);
            ChooserMultiEvalResult mRes{};
            CHECK(cRt->EvaluateMulti(ctx, mRes));
            CHECK(mRes.Count == 2u);
            CHECK(mRes.Entries[0].ResultAssetRef == "DB_Slow.kiteasset");
            CHECK(mRes.Entries[1].ResultAssetRef == "DB_Fast.kiteasset");
        }

        // Verify A019 catches missing member DB ref.
        PoseSearchNormalizationSetDefinition badN = nDef;
        badN.Id = "psns-bad";
        badN.Name = "PSNS_Bad";
        badN.DatabaseRefs.push_back("Missing_DB.kiteasset");
        CHECK(AnimationAssetCodec::SavePoseSearchNormalizationSet((dir / "PSNS_Bad.kiteasset").string(), badN));
        std::vector<CookGraphDiagnostic> diags = LintTempDir(dir);
        bool sawA019 = false;
        for (const auto& d : diags) {
            if (d.Code == "A019") { sawA019 = true; break; }
        }
        CHECK(sawA019);
    }

    void TestM63ReplicationFullLoop() {
        auto rig = BuildTestRig();
        auto slowClip = BuildMovingClip("RepSlow", 1.5f, 0.0f, 1.0f);
        auto fastClip = BuildMovingClip("RepFast", 5.0f, 0.0f, 1.0f);
        const std::string rigSig = SkeletonDefinition::ComputeSignature(rig->GetBones());
        PoseSearchSchemaDefinition schema = PoseSearchSchemaDefinition::CreateDefaultPastFutureSchema("pelvis", "foot_l", "foot_r");

        PoseSearchDatabaseDefinition dA; dA.Id = "DB_A"; dA.Name = "DB_A"; dA.SkeletonRef = "inline"; dA.CompatibilitySignature = rigSig; dA.ClipRefs = { "RepSlow" };
        PoseSearchDatabaseDefinition dB; dB.Id = "DB_B"; dB.Name = "DB_B"; dB.SkeletonRef = "inline"; dB.CompatibilitySignature = rigSig; dB.ClipRefs = { "RepFast" };
        std::shared_ptr<PoseSearchDatabase> dbA, dbB;
        std::string err;
        CHECK(PoseSearchDatabase::BuildFromClipsWithSchema(dA, schema, *rig, { slowClip }, dbA, &err));
        CHECK(PoseSearchDatabase::BuildFromClipsWithSchema(dB, schema, *rig, { fastClip }, dbB, &err));

        ChooserTableDefinition cDef;
        cDef.Id = "cht-rep"; cDef.Name = "CHT_Rep";
        cDef.Columns = { { "UseB", ChooserColumnKind::Bool } };
        cDef.Rows = {
            { "A", 10, ChooserResultKind::PoseSearchDatabase, "DB_A", {}, { { ChooserCellMatchOp::Equal, false } }, 0.0f },
            { "B", 5,  ChooserResultKind::PoseSearchDatabase, "DB_B", {}, { { ChooserCellMatchOp::Equal, true } }, 0.0f }
        };
        auto cTable = ChooserTable::Compile(cDef, &err);

        AnimatorControllerDefinition ctrlDef;
        ctrlDef.Id = "ctrl-rep"; ctrlDef.Name = "Ctrl_Rep"; ctrlDef.EntryStateId = "st-mm";
        ParameterDefinition pUseB;
        pUseB.Id = "p-useb"; pUseB.Name = "UseB"; pUseB.Type = AnimatorParameterType::Bool; pUseB.Default = false;
        ctrlDef.Parameters.push_back(pUseB);
        StateDefinition st; st.Id = "st-mm"; st.Name = "MM"; st.NodeType = AnimationNodeType::MotionMatching; st.MotionAssetRef = "DB_A"; st.Loop = true;
        StateDefinition stB; stB.Id = "st-fast"; stB.Name = "FastRef"; stB.NodeType = AnimationNodeType::Clip; stB.MotionAssetRef = "RepFast"; stB.Loop = true;
        ctrlDef.States.push_back(st);
        ctrlDef.States.push_back(stB);
        ControllerCompileExtras extras;
        extras.PoseSearchDatabases["DB_A"] = dbA;
        extras.PoseSearchDatabases["DB_B"] = dbB;
        extras.ChooserTables["CHT_Rep"] = cTable;
        std::unordered_map<std::string, std::shared_ptr<const AnimationClip>> clips{ { "RepSlow", slowClip }, { "RepFast", fastClip } };
        auto prog = CompiledControllerProgram::Compile(ctrlDef, rig, clips, &err, &extras);
        CHECK(prog != nullptr);
        if (!prog) return;
        // Inject ChooserNode manually so DatabaseHash16 lookup can find DB_B on proxy.
        auto mutProg = std::make_shared<CompiledControllerProgram>(*prog);
        CompiledChooserNode cn;
        cn.Name = "CHT_Rep";
        cn.Table = cTable;
        cn.BoundDatabases = { dbA, dbB };
        mutProg->ChooserNodes.push_back(cn);

        NetworkSessionConfig cfg{};
        cfg.Backend = "loopback";
        cfg.MaxPeers = 4u;
        NetworkSession srvSess, cliSess;
        std::string netErr;
        CHECK(srvSess.StartServer(cfg, NetworkEndpoint::Parse("127.0.0.1:49241"), true, &netErr));
        CHECK(cliSess.Connect(cfg, NetworkEndpoint::Parse("127.0.0.1:49241"), &netErr));
        for (int i = 0; i < 20; ++i) {
            srvSess.Tick(0.016f);
            cliSess.Tick(0.016f);
        }
        CHECK(cliSess.GetLocalPeerId() != kInvalidPeerId && srvSess.GetConnectedPeerCount() == 1u);

        Scene srvScene, cliScene;
        auto srvEnt = srvScene.CreateEntity("Hero");
        srvEnt.AddComponent<NetworkIdentityComponent>().NetId = 42u;
        srvEnt.AddComponent<MotionMatchReplicationComponent>().Enabled = true;
        auto makeAnimator = [&](const std::shared_ptr<const CompiledControllerProgram>& p) {
            auto a = std::make_shared<Animator>(rig);
            auto sm = std::make_shared<AnimationStateMachine>();
            sm->BindCompiledProgram(p);
            a->SetStateMachine(sm);
            return a;
        };

        auto& srvAnim = srvEnt.AddComponent<AnimatorComponent>();
        srvAnim.AnimatorInstance = makeAnimator(mutProg);
        auto& srvInst = srvAnim.AnimatorInstance->GetStateMachine()->GetMutableInstanceState();
        srvInst.SetBool("UseB", true);
        srvInst.SetActivePoseSearchDatabase(dbB);
        srvInst.StepFixed(0.05f);

        auto cliEnt = cliScene.CreateEntity("Hero");
        cliEnt.AddComponent<NetworkIdentityComponent>().NetId = 42u;
        cliEnt.AddComponent<MotionMatchReplicationComponent>().Enabled = true;
        auto& cliAnim = cliEnt.AddComponent<AnimatorComponent>();
        cliAnim.AnimatorInstance = makeAnimator(mutProg);
        auto& cliInst = cliAnim.AnimatorInstance->GetStateMachine()->GetMutableInstanceState();
        cliInst.SetMotionMatchSimulatedProxy(true);

        SceneReplicationManager srvRep, cliRep;
        srvRep.AttachSession(&srvSess);
        cliRep.AttachSession(&cliSess);
        srvRep.EnsureNetId(srvScene, static_cast<entt::entity>(srvEnt));
        cliRep.EnsureNetId(cliScene, static_cast<entt::entity>(cliEnt));
        srvRep.TickServer(srvScene, 0.2f, 1u);
        const auto pkt = srvRep.BuildEntitySnapshotPacket(srvScene, 42u, 1u, true, cliSess.GetLocalPeerId());
        CHECK(!pkt.empty());
        const auto& srvState = srvEnt.GetComponent<MotionMatchReplicationComponent>().GetState();
        CHECK(srvState.IsValid());
        CHECK(srvState.DatabaseHash16 == HashPoseSearchDatabaseName16("DB_B"));

        CHECK(cliRep.HandlePacket(cliScene, 1u, pkt.data(), pkt.size(), 1u, 0.2));
        CHECK(cliInst.GetActivePoseSearchDatabase() != nullptr);
        if (cliInst.GetActivePoseSearchDatabase()) {
            CHECK(cliInst.GetActivePoseSearchDatabase()->GetName() == "DB_B");
        }
        CHECK(cliInst.GetMotionMatchSearchCount() == 0u);

        cliSess.Shutdown();
        srvSess.Shutdown();
    }

    void TestTrajectoryVelocityChannel() {
        auto rig = BuildTestRig();
        PoseSearchSchemaDefinition schema = PoseSearchSchemaDefinition::CreateDefaultPastFutureSchema("pelvis", "foot_l", "foot_r");
        schema.Channels.push_back({ PoseSearchChannelKind::TrajectoryVelocity, -0.2f, {}, 1.2f, 0.50f });
        schema.Channels.push_back({ PoseSearchChannelKind::TrajectoryVelocity, 0.2f, {}, 1.8f, 0.50f });
        schema.Channels.push_back({ PoseSearchChannelKind::TrajectoryVelocity, 0.4f, {}, 1.8f, 0.50f });
        schema.Channels.push_back({ PoseSearchChannelKind::TrajectoryVelocity, 0.8f, {}, 1.4f, 0.50f });

        std::vector<std::string> errs;
        CHECK(schema.Validate(&errs));
        CHECK(schema.ComputeTotalFeatureDim() == 43u);

        SHA256Digest key{};
        std::vector<uint8_t> ktdcBytes;
        std::string err;
        CHECK(schema.SerializeToKTDC(key, ktdcBytes, &err));
        PoseSearchSchemaDefinition roundTrip;
        CHECK(PoseSearchSchemaDefinition::DeserializeFromKTDC(ktdcBytes, roundTrip, &err));
        CHECK(roundTrip.ComputeTotalFeatureDim() == 43u);

        auto fwdClip = BuildMovingClip("FwdRun", 5.0f, 0.0f, 1.2f);
        auto stopClip = BuildMovingClip("IdleStop", 0.0f, 0.0f, 1.2f);
        PoseSearchDatabaseDefinition dbDef;
        dbDef.Id = "db-traj-vel";
        dbDef.Name = "TrajVelDB";
        dbDef.SkeletonRef = "rig";
        dbDef.CompatibilitySignature = SkeletonDefinition::ComputeSignature(rig->GetBones());
        dbDef.SampleRate = 30.0f;
        dbDef.PelvisBoneName = "pelvis";
        dbDef.LeftFootBoneName = "foot_l";
        dbDef.RightFootBoneName = "foot_r";
        dbDef.ClipRefs = { "FwdRun", "IdleStop" };

        std::shared_ptr<PoseSearchDatabase> db;
        CHECK(PoseSearchDatabase::BuildFromClipsWithSchema(dbDef, roundTrip, *rig, { fwdClip, stopClip }, db, &err));
        CHECK(db != nullptr && !db->IsEmpty());
        if (!db) return;

        PoseSearchQuery qRun{};
        qRun.UsePoseFeatures = false;
        qRun.HasTrajectoryVelocity = true;
        qRun.FutureTrajectoryCount = 3u;
        qRun.FutureTrajectoryOffsets = { 0.2f, 0.4f, 0.8f };
        for (size_t i = 0; i < 3u; ++i) {
            qRun.FutureTrajectoryPosXZ[i] = glm::vec2(0.0f, 5.0f * qRun.FutureTrajectoryOffsets[i]);
            qRun.FutureTrajectoryFacingXZ[i] = glm::vec2(0.0f, 1.0f);
            qRun.FutureTrajectoryVelXZ[i] = glm::vec2(0.0f, 5.0f);
        }
        const auto rRun = db->Query(qRun);
        CHECK(rRun.Valid && rRun.ClipIndex == 0u);

        PoseSearchQuery qStop{};
        qStop.UsePoseFeatures = false;
        qStop.HasTrajectoryVelocity = true;
        qStop.FutureTrajectoryCount = 3u;
        qStop.FutureTrajectoryOffsets = { 0.2f, 0.4f, 0.8f };
        for (size_t i = 0; i < 3u; ++i) {
            qStop.FutureTrajectoryPosXZ[i] = glm::vec2(0.0f);
            qStop.FutureTrajectoryFacingXZ[i] = glm::vec2(0.0f, 1.0f);
            qStop.FutureTrajectoryVelXZ[i] = glm::vec2(0.0f);
        }
        const auto rStop = db->Query(qStop);
        CHECK(rStop.Valid && rStop.ClipIndex == 1u);
    }

} // namespace

int main() {
    TestBlendSpaceLoaderCookerAndFacing();
    TestPCAPQMirrorParity();
    TestNormalizationSetAndMultiDBChooser();
    TestM63ReplicationFullLoop();
    TestTrajectoryVelocityChannel();

    if (g_Failures == 0) {
        std::printf("[PASS] KiteM64BNormalizationAndWiringTests\n");
        return 0;
    }
    std::fprintf(stderr, "[FAIL] KiteM64BNormalizationAndWiringTests: %d failure(s)\n", g_Failures);
    return 1;
}
