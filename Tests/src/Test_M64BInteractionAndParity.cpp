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
#include <Kite/JobSystem.hpp>
#include <Kite/MotionMatchReplication.hpp>
#include <Kite/NetworkSession.hpp>
#include <Kite/PoseSearchCooker.hpp>
#include <Kite/PoseSearchDatabase.hpp>
#include <Kite/PoseSearchInteraction.hpp>
#include <Kite/PoseSearchNormalizationSet.hpp>
#include <Kite/PoseSearchSchema.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneReplicationManager.hpp>
#include <Kite/Skeleton.hpp>

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <new>
#include <random>
#include <string>
#include <vector>

using namespace Kite;

namespace {

    std::atomic<bool> g_TrackAllocs{ false };
    std::atomic<size_t> g_AllocCount{ 0u };

} // namespace

void* operator new(std::size_t size) {
    if (g_TrackAllocs.load(std::memory_order_relaxed)) {
        g_AllocCount.fetch_add(1u, std::memory_order_relaxed);
    }
    if (size == 0u) size = 1u;
    void* p = std::malloc(size);
    if (!p) throw std::bad_alloc();
    return p;
}

void operator delete(void* ptr) noexcept {
    std::free(ptr);
}

void operator delete(void* ptr, std::size_t) noexcept {
    std::free(ptr);
}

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
        def.Id = "skel-m64b-int";
        def.Name = "M64B_IntRig";
        Bone root; root.Name = "pelvis"; root.ParentID = -1; root.LocalTransform = glm::mat4(1.0f);
        Bone fl;   fl.Name = "foot_l";   fl.ParentID = 0;  fl.LocalTransform = glm::translate(glm::mat4(1.0f), glm::vec3(-0.15f, -0.9f, 0.0f));
        Bone fr;   fr.Name = "foot_r";   fr.ParentID = 0;  fr.LocalTransform = glm::translate(glm::mat4(1.0f), glm::vec3(0.15f, -0.9f, 0.0f));
        def.Bones = { root, fl, fr };
        def.CompatibilitySignature = SkeletonDefinition::ComputeSignature(def.Bones);
        return BuildAnimationSkeleton(def);
    }

    std::shared_ptr<AnimationClip> BuildMovingClip(const std::string& name, float speedZ, float yawRad = 0.0f, float dur = 1.0f) {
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
            const float yaw = yawRad * t;
            rootCh.Positions.push_back({ t, glm::vec3(0.0f, 0.9f, speedZ * t) });
            rootCh.Rotations.push_back({ t, glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f)) });
            rootCh.Scales.push_back({ t, glm::vec3(1.0f) });
        }
        clip->AddChannel(rootCh);
        return clip;
    }

    void SaveClipAsset(const std::filesystem::path& path,
                       const std::string& id,
                       const std::string& name,
                       const std::string& skelRef,
                       const std::string& rigSig,
                       float speedZ,
                       float yawRate = 0.0f,
                       float dur = 1.0f) {
        AnimationClipDefinition cd;
        cd.Id = id;
        cd.Name = name;
        cd.SkeletonRef = skelRef;
        cd.CompatibilitySignature = rigSig;
        cd.Duration = dur;
        cd.FrameRate = 30.0f;
        AnimationChannel ch;
        ch.BoneName = "pelvis";
        const int frames = static_cast<int>(dur * 30.0f) + 1;
        for (int i = 0; i < frames; ++i) {
            const float t = std::min(dur, static_cast<float>(i) / 30.0f);
            ch.Positions.push_back({ t, glm::vec3(0.0f, 0.9f, speedZ * t) });
            ch.Rotations.push_back({ t, glm::angleAxis(yawRate * t, glm::vec3(0.0f, 1.0f, 0.0f)) });
            ch.Scales.push_back({ t, glm::vec3(1.0f) });
        }
        cd.Channels.push_back(std::move(ch));
        CHECK(AnimationAssetCodec::SaveAnimationClipInline(path.string(), cd));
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
            pf << "Project:\n  SchemaVersion: 2\n  Name: TestM64B\n  StartScene: Empty.kitescene\n  AssetDirectory: .\n";
        }
        {
            std::ofstream sf(dir / "Empty.kitescene");
            sf << "Scene: Empty\nEntities: []\n";
        }
        return AssetLinter::LintProject(projPath).Diagnostics;
    }

    std::shared_ptr<Animator> MakeAnimator(const std::shared_ptr<const Skeleton>& rig,
                                           const std::shared_ptr<const CompiledControllerProgram>& prog) {
        auto anim = std::make_shared<Animator>(rig);
        auto sm = std::make_shared<AnimationStateMachine>();
        sm->BindCompiledProgram(prog);
        anim->SetStateMachine(sm);
        return anim;
    }

    void TestInteractionAssetCookLintKDAndCoordinator() {
        const auto dir = MakeTempDir("kite_m64b_interaction_test");
        FileSystem::SetAssetDirectory(dir);
        auto rig = BuildTestRig();
        const std::string rigSig = SkeletonDefinition::ComputeSignature(rig->GetBones());

        SkeletonDefinition skelDef;
        skelDef.Id = "skel-int";
        skelDef.Name = "Rig_Int";
        skelDef.Bones = rig->GetBones();
        skelDef.CompatibilitySignature = rigSig;
        CHECK(AnimationAssetCodec::SaveSkeleton((dir / "Rig.kiteasset").string(), skelDef));

        SaveClipAsset(dir / "FrontA.kiteasset", "c-fa", "FrontA", "Rig.kiteasset", rigSig, 0.5f, 0.0f, 1.0f);
        SaveClipAsset(dir / "FrontB.kiteasset", "c-fb", "FrontB", "Rig.kiteasset", rigSig, 0.2f, 0.0f, 1.0f);
        SaveClipAsset(dir / "RearA.kiteasset", "c-ra", "RearA", "Rig.kiteasset", rigSig, 0.4f, 0.0f, 1.0f);
        SaveClipAsset(dir / "RearB.kiteasset", "c-rb", "RearB", "Rig.kiteasset", rigSig, -0.2f, 0.0f, 1.0f);

        PoseSearchInteractionDatabaseDefinition def;
        def.Id = "psin-takedown";
        def.Name = "PSIN_Takedown";
        def.SkeletonARef = "Rig.kiteasset";
        def.SkeletonBRef = "Rig.kiteasset";
        def.CompatibilitySignatureA = rigSig;
        def.CompatibilitySignatureB = rigSig;

        PoseSearchInteractionPairDef pFront;
        pFront.PairId = "Front";
        pFront.ActorAClipRef = "FrontA.kiteasset";
        pFront.ActorBClipRef = "FrontB.kiteasset";
        pFront.InitialActorBOffsetLocal = glm::vec3(0.0f, 0.0f, 1.4f);
        pFront.InitialActorBYawOffsetRad = 3.14159265f;
        def.Pairs.push_back(pFront);

        PoseSearchInteractionPairDef pRear;
        pRear.PairId = "Rear";
        pRear.ActorAClipRef = "RearA.kiteasset";
        pRear.ActorBClipRef = "RearB.kiteasset";
        pRear.InitialActorBOffsetLocal = glm::vec3(0.0f, 0.0f, -1.3f);
        pRear.InitialActorBYawOffsetRad = 0.0f;
        def.Pairs.push_back(pRear);

        const std::string dbPath = (dir / "PSIN_Takedown.kiteasset").string();
        CHECK(AnimationAssetCodec::SavePoseSearchInteractionDatabase(dbPath, def));

        PoseSearchInteractionDatabaseDefinition loadedDef;
        std::string err;
        CHECK(AnimationAssetCodec::LoadPoseSearchInteractionDatabase(dbPath, loadedDef, &err));
        CHECK(loadedDef.Pairs.size() == 2u);
        CHECK(loadedDef.Pairs[0].PairId == "Front");
        CHECK(loadedDef.Pairs[1].PairId == "Rear");

        // Cook to KTDC PSIN and round-trip deserialize.
        SHA256Digest productKey{};
        std::vector<uint8_t> ktdcBytes;
        CHECK(PoseSearchCooker::CookPoseSearchInteractionDatabaseBinary(dbPath, productKey, ktdcBytes, err));
        CHECK(ktdcBytes.size() > 32u);
        std::shared_ptr<PoseSearchInteractionDatabase> cookedDb;
        CHECK(PoseSearchInteractionDatabase::DeserializeFromKTDC(ktdcBytes, cookedDb, &err));
        CHECK(cookedDb != nullptr);
        if (cookedDb) {
            CHECK(cookedDb->GetPairCount() == 2u);
            CHECK(cookedDb->GetSampleCount() >= 60u);
            CHECK(cookedDb->GetKDNodeCount() >= 1u);

            // KD-Tree vs linear exactness + 0 heap allocations.
            std::mt19937 rng(42u);
            std::uniform_real_distribution<float> posDist(-2.5f, 2.5f);
            std::uniform_real_distribution<float> velDist(-2.0f, 2.0f);
            std::uniform_real_distribution<float> angDist(-3.14159f, 3.14159f);
            g_AllocCount.store(0u, std::memory_order_relaxed);
            g_TrackAllocs.store(true, std::memory_order_relaxed);
            for (int i = 0; i < 64; ++i) {
                PoseSearchInteractionQuery q{};
                q.ActorBRelativePos = glm::vec3(posDist(rng), 0.0f, posDist(rng));
                const float a = angDist(rng);
                q.ActorBRelativeHeadingXZ = glm::vec2(std::sin(a), std::cos(a));
                q.ActorAVelocityLocal = glm::vec3(velDist(rng), 0.0f, velDist(rng));
                q.ActorBVelocityLocal = glm::vec3(velDist(rng), 0.0f, velDist(rng));
                const auto kdRes = cookedDb->QuerySynchronized(q, UINT32_MAX, 0.0f, -0.15f);
                const auto linRes = cookedDb->QuerySynchronizedLinear(q, UINT32_MAX, 0.0f, -0.15f);
                CHECK(kdRes.Valid && linRes.Valid);
                CHECK(kdRes.PairIndex == linRes.PairIndex);
                CHECK(std::abs(kdRes.Cost - linRes.Cost) <= 1e-4f);
            }
            g_TrackAllocs.store(false, std::memory_order_relaxed);
            CHECK(g_AllocCount.load(std::memory_order_relaxed) == 0u);
        }

        // AssetLinter A021: clean DB has 0 A021 diagnostics; bad DB triggers A021.
        auto cleanDiags = LintTempDir(dir);
        int cleanA021 = 0;
        for (const auto& d : cleanDiags) {
            if (d.Code == "A021") ++cleanA021;
        }
        CHECK(cleanA021 == 0);

        PoseSearchInteractionDatabaseDefinition badDef = def;
        badDef.Id = "psin-bad";
        badDef.CompatibilitySignatureA = "deadbeef";
        badDef.Pairs[0].ActorBClipRef = "DoesNotExist.kiteasset";
        CHECK(AnimationAssetCodec::SavePoseSearchInteractionDatabase((dir / "PSIN_Bad.kiteasset").string(), badDef));
        auto badDiags = LintTempDir(dir);
        int badA021 = 0;
        for (const auto& d : badDiags) {
            if (d.Code == "A021") ++badA021;
        }
        CHECK(badA021 >= 2);

        // Dual-actor Scene coordinator test.
        auto frontA = LoadAnimationClipResource("FrontA.kiteasset", rig, dbPath, &err);
        auto frontB = LoadAnimationClipResource("FrontB.kiteasset", rig, dbPath, &err);
        auto rearA = LoadAnimationClipResource("RearA.kiteasset", rig, dbPath, &err);
        auto rearB = LoadAnimationClipResource("RearB.kiteasset", rig, dbPath, &err);
        CHECK(frontA && frontB && rearA && rearB);

        auto compileActorProg = [&](const std::string& id, const std::string& c1Name, const std::shared_ptr<const AnimationClip>& c1,
                                    const std::string& c2Name, const std::shared_ptr<const AnimationClip>& c2) {
            AnimatorControllerDefinition cd;
            cd.Id = id; cd.Name = id; cd.EntryStateId = "s1";
            StateDefinition s1; s1.Id = "s1"; s1.Name = c1Name; s1.NodeType = AnimationNodeType::Clip; s1.MotionAssetRef = c1Name; s1.Loop = true;
            StateDefinition s2; s2.Id = "s2"; s2.Name = c2Name; s2.NodeType = AnimationNodeType::Clip; s2.MotionAssetRef = c2Name; s2.Loop = true;
            cd.States = { s1, s2 };
            std::unordered_map<std::string, std::shared_ptr<const AnimationClip>> clips{ { c1Name, c1 }, { c2Name, c2 } };
            return CompiledControllerProgram::Compile(cd, rig, clips, &err);
        };
        auto progA = compileActorProg("ctrl-a", "FrontA.kiteasset", frontA, "RearA.kiteasset", rearA);
        auto progB = compileActorProg("ctrl-b", "FrontB.kiteasset", frontB, "RearB.kiteasset", rearB);
        CHECK(progA && progB);

        Scene scene;
        auto entA = scene.CreateEntity("Initiator");
        auto entB = scene.CreateEntity("Responder");
        entA.GetComponent<TransformComponent>().Translation = glm::vec3(0.0f, 0.0f, 0.0f);
        entB.GetComponent<TransformComponent>().Translation = glm::vec3(0.0f, 0.0f, 1.4f);
        entB.GetComponent<TransformComponent>().Rotation = glm::angleAxis(3.14159265f, glm::vec3(0.0f, 1.0f, 0.0f));

        auto& acA = entA.AddComponent<AnimatorComponent>();
        acA.AnimatorInstance = MakeAnimator(rig, progA);
        auto& acB = entB.AddComponent<AnimatorComponent>();
        acB.AnimatorInstance = MakeAnimator(rig, progB);

        auto& warpA = entA.AddComponent<MotionWarpTargetComponent>();
        auto& warpB = entB.AddComponent<MotionWarpTargetComponent>();

        auto& immA = entA.AddComponent<InteractionMotionMatchComponent>();
        immA.Enabled = true;
        immA.IsInitiator = true;
        immA.InteractionDatabasePath = "PSIN_Takedown.kiteasset";
        immA.PartnerEntityUUID = entB.GetUUID();
        immA.TriggerDistance = 3.0f;
        immA.TriggerIntervalSeconds = 0.08f;
        immA.UpdateWarpTargets = true;
        immA.WarpTargetName = "Partner";

        auto& immB = entB.AddComponent<InteractionMotionMatchComponent>();
        immB.Enabled = true;
        immB.IsInitiator = false;

        scene.OnRuntimeStart();
        scene.OnUpdateRuntime(Timestep(1.0f / 60.0f));
        CHECK(immA.Active && immB.Active);
        CHECK(immA.ActivePairIndex == immB.ActivePairIndex);
        CHECK(immA.ActivePairIndex == 0u); // Front pair
        CHECK(std::abs(immA.SharedTime - immB.SharedTime) <= 1e-5f);
        CHECK(immA.SyncCount >= 1u && immB.SyncCount >= 1u);
        CHECK(!warpA.Targets.empty() && !warpB.Targets.empty());
        CHECK(acA.AnimatorInstance->GetStateMachine()->GetMutableInstanceState().GetMotionMatchBlendStack().GetActiveLayerCount() >= 1u);
        CHECK(acB.AnimatorInstance->GetStateMachine()->GetMutableInstanceState().GetMotionMatchBlendStack().GetActiveLayerCount() >= 1u);

        const float t0 = immA.SharedTime;
        scene.OnUpdateRuntime(Timestep(1.0f / 30.0f));
        CHECK(immA.SharedTime > t0);
        CHECK(std::abs(immA.SharedTime - immB.SharedTime) <= 1e-5f);
        const uint32_t infoPair = immA.ActivePairIndex;
        const float infoTime = immA.SharedTime;
        const uint32_t infoSync = immA.SyncCount;
        scene.OnRuntimeStop();

        // RelativeActor schema channel evaluation sanity.
        PoseSearchSchemaDefinition relSchema = PoseSearchSchemaDefinition::CreateDefaultPastFutureSchema("pelvis", "foot_l", "foot_r");
        relSchema.Channels.push_back({ PoseSearchChannelKind::RelativeActorPosition, 0.0f, "", 2.0f, 0.01f, PoseSearchInteractionRole::Responder });
        relSchema.Channels.push_back({ PoseSearchChannelKind::RelativeActorHeading, 0.0f, "", 1.5f, 0.01f, PoseSearchInteractionRole::Responder });
        PoseSearchDatabaseDefinition relDbDef;
        relDbDef.Id = "db-rel"; relDbDef.Name = "DB_Rel"; relDbDef.SkeletonRef = "inline"; relDbDef.CompatibilitySignature = rigSig;
        relDbDef.ClipRefs = { "FrontA" };
        std::shared_ptr<PoseSearchDatabase> relDb;
        CHECK(PoseSearchDatabase::BuildFromClipsWithSchema(relDbDef, relSchema, *rig, { frontA }, relDb, &err));
        if (relDb) {
            PoseSearchQuery qRel{};
            qRel.HasRelativeActor = true;
            qRel.RelativeActorPos = glm::vec3(0.5f, 0.0f, 1.8f);
            qRel.RelativeActorHeadingXZ = glm::vec2(1.0f, 0.0f);
            const auto r1 = relDb->Query(qRel);
            CHECK(r1.Valid);
        }
        std::printf("[INFO] M64B-D1.1 InteractionMM: pair=%u t=%.3f sync=%u cleanA021=%d badA021=%d\n",
                    infoPair, infoTime, infoSync, cleanA021, badA021);
    }

    void TestNetworkedProxyParity() {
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
        cDef.Id = "cht-rep2"; cDef.Name = "CHT_Rep2";
        cDef.Columns = { { "UseB", ChooserColumnKind::Bool } };
        cDef.Rows = {
            { "A", 10, ChooserResultKind::PoseSearchDatabase, "DB_A", {}, { { ChooserCellMatchOp::Equal, false } }, 0.0f },
            { "B", 5,  ChooserResultKind::PoseSearchDatabase, "DB_B", {}, { { ChooserCellMatchOp::Equal, true } }, 0.0f }
        };
        auto cTable = ChooserTable::Compile(cDef, &err);

        AnimatorControllerDefinition ctrlDef;
        ctrlDef.Id = "ctrl-rep2"; ctrlDef.Name = "Ctrl_Rep2"; ctrlDef.EntryStateId = "st-mm";
        ParameterDefinition pUseB; pUseB.Id = "p-useb"; pUseB.Name = "UseB"; pUseB.Type = AnimatorParameterType::Bool; pUseB.Default = false;
        ctrlDef.Parameters.push_back(pUseB);
        StateDefinition st; st.Id = "st-mm"; st.Name = "MM"; st.NodeType = AnimationNodeType::MotionMatching; st.MotionAssetRef = "DB_A"; st.Loop = true;
        StateDefinition stB; stB.Id = "st-fast"; stB.Name = "FastRef"; stB.NodeType = AnimationNodeType::Clip; stB.MotionAssetRef = "RepFast"; stB.Loop = true;
        ctrlDef.States = { st, stB };
        ControllerCompileExtras extras;
        extras.PoseSearchDatabases["DB_A"] = dbA;
        extras.PoseSearchDatabases["DB_B"] = dbB;
        extras.ChooserTables["CHT_Rep2"] = cTable;
        std::unordered_map<std::string, std::shared_ptr<const AnimationClip>> clips{ { "RepSlow", slowClip }, { "RepFast", fastClip } };
        auto prog = CompiledControllerProgram::Compile(ctrlDef, rig, clips, &err, &extras);
        CHECK(prog != nullptr);
        if (!prog) return;
        auto mutProg = std::make_shared<CompiledControllerProgram>(*prog);
        CompiledChooserNode cn; cn.Name = "CHT_Rep2"; cn.Table = cTable; cn.BoundDatabases = { dbA, dbB };
        mutProg->ChooserNodes.push_back(cn);

        NetworkSessionConfig cfg{}; cfg.Backend = "loopback"; cfg.MaxPeers = 4u;
        NetworkSession srvSess, cliSess;
        std::string netErr;
        CHECK(srvSess.StartServer(cfg, NetworkEndpoint::Parse("127.0.0.1:49341"), true, &netErr));
        CHECK(cliSess.Connect(cfg, NetworkEndpoint::Parse("127.0.0.1:49341"), &netErr));
        for (int i = 0; i < 20; ++i) { srvSess.Tick(0.016f); cliSess.Tick(0.016f); }

        Scene srvScene, cliScene;
        auto srvEnt = srvScene.CreateEntity("Hero");
        srvEnt.AddComponent<NetworkIdentityComponent>().NetId = 77u;
        srvEnt.AddComponent<MotionMatchReplicationComponent>().Enabled = true;
        auto& srvAnim = srvEnt.AddComponent<AnimatorComponent>();
        srvAnim.AnimatorInstance = MakeAnimator(rig, mutProg);
        auto& srvInst = srvAnim.AnimatorInstance->GetStateMachine()->GetMutableInstanceState();
        srvInst.SetBool("UseB", true);
        srvInst.SetActivePoseSearchDatabase(dbB);
        srvInst.StepFixed(0.05f);

        auto cliEnt = cliScene.CreateEntity("Hero");
        cliEnt.AddComponent<NetworkIdentityComponent>().NetId = 77u;
        cliEnt.AddComponent<MotionMatchReplicationComponent>().Enabled = true;
        auto& cliAnim = cliEnt.AddComponent<AnimatorComponent>();
        cliAnim.AnimatorInstance = MakeAnimator(rig, mutProg);
        auto& cliInst = cliAnim.AnimatorInstance->GetStateMachine()->GetMutableInstanceState();
        cliInst.SetMotionMatchSimulatedProxy(true);

        SceneReplicationManager srvRep, cliRep;
        srvRep.AttachSession(&srvSess);
        cliRep.AttachSession(&cliSess);
        srvRep.EnsureNetId(srvScene, static_cast<entt::entity>(srvEnt));
        cliRep.EnsureNetId(cliScene, static_cast<entt::entity>(cliEnt));
        srvRep.TickServer(srvScene, 0.2f, 1u);
        const auto pkt = srvRep.BuildEntitySnapshotPacket(srvScene, 77u, 1u, true, cliSess.GetLocalPeerId());
        CHECK(!pkt.empty());
        CHECK(cliRep.HandlePacket(cliScene, 1u, pkt.data(), pkt.size(), 1u, 0.2));
        CHECK(cliInst.GetActivePoseSearchDatabase() != nullptr &&
              cliInst.GetActivePoseSearchDatabase()->GetName() == "DB_B");
        CHECK(cliInst.GetMotionMatchSearchCount() == 0u);

        // Verify simulated 40ms RTT (20ms half-RTT catch-up) + BlendSpace ParamX/Y parity.
        auto state = srvEnt.GetComponent<MotionMatchReplicationComponent>().GetState();
        state.Sequence = static_cast<uint16_t>(state.Sequence + 1u);
        state.QuantizedTimeMs = 250u;
        state.Flags |= kMotionMatchRepFlagIsBlendSpace;
        CHECK(cliInst.ApplyReplicatedMotionMatchState(state, 0.020f, 1.75f, -0.50f));
        CHECK(cliInst.GetMotionMatchActiveTime() >= 0.265f);
        float px = 0.0f, py = 0.0f;
        cliInst.GetMotionMatchActiveBlendSpaceParams(px, py);
        CHECK(std::abs(px - 1.75f) <= 1e-2f && std::abs(py - (-0.50f)) <= 1e-2f);
        CHECK(cliInst.GetMotionMatchSearchCount() == 0u);

        cliSess.Shutdown();
        srvSess.Shutdown();
        std::printf("[INFO] M64B-D1.1 ProxyParity: activeDB=%s t=%.3f param=(%.2f,%.2f) proxySearches=%u\n",
                    cliInst.GetActivePoseSearchDatabase() ? cliInst.GetActivePoseSearchDatabase()->GetName().c_str() : "null",
                    cliInst.GetMotionMatchActiveTime(), px, py, cliInst.GetMotionMatchSearchCount());
    }

    void TestMultiDBJointQueryLatencyAndZeroAlloc() {
        auto rig = BuildTestRig();
        const std::string rigSig = SkeletonDefinition::ComputeSignature(rig->GetBones());
        PoseSearchSchemaDefinition schema = PoseSearchSchemaDefinition::CreateDefaultPastFutureSchema("pelvis", "foot_l", "foot_r");

        std::array<std::shared_ptr<PoseSearchDatabase>, 4> dbs;
        std::vector<std::shared_ptr<const PoseSearchDatabase>> constDbs;
        std::string err;
        for (int i = 0; i < 4; ++i) {
            auto c = BuildMovingClip("DBClip_" + std::to_string(i), 1.5f + static_cast<float>(i) * 1.2f, 0.0f, 1.0f);
            PoseSearchDatabaseDefinition d;
            d.Id = "MultiDB_" + std::to_string(i);
            d.Name = d.Id;
            d.SkeletonRef = "inline";
            d.CompatibilitySignature = rigSig;
            d.ClipRefs = { c->GetName() };
            CHECK(PoseSearchDatabase::BuildFromClipsWithSchema(d, schema, *rig, { c }, dbs[i], &err));
            constDbs.push_back(dbs[i]);
        }

        PoseSearchNormalizationStats stats{};
        CHECK(PoseSearchNormalizationSet::ComputeSharedStats(constDbs, stats, &err));
        for (auto& db : dbs) {
            CHECK(db->ReNormalizeWithSharedStats(stats, &err));
        }

        ChooserTableDefinition cDef;
        cDef.Id = "cht-multi4"; cDef.Name = "CHT_Multi4"; cDef.MultiSelect = true;
        cDef.Columns = { { "Active", ChooserColumnKind::Bool } };
        for (int i = 0; i < 4; ++i) {
            cDef.Rows.push_back({ "R" + std::to_string(i), 10, ChooserResultKind::PoseSearchDatabase,
                                  "MultiDB_" + std::to_string(i), {}, { { ChooserCellMatchOp::Equal, true } }, 0.0f });
        }
        auto table = ChooserTable::Compile(cDef, &err);
        CHECK(table != nullptr);

        ChooserEvalContext ctx;
        ctx.SetBool("Active", true);
        PoseSearchQuery q{};
        q.TrajectoryPosXZ[0] = glm::vec2(0.0f, 0.6f);
        q.TrajectoryPosXZ[1] = glm::vec2(0.0f, 1.2f);
        q.TrajectoryPosXZ[2] = glm::vec2(0.0f, 2.4f);

        // Warmup
        ChooserMultiEvalResult mRes{};
        CHECK(table->EvaluateMulti(ctx, mRes));
        CHECK(mRes.Count == 4u);

        constexpr int kIters = 200;
        g_AllocCount.store(0u, std::memory_order_relaxed);
        g_TrackAllocs.store(true, std::memory_order_relaxed);
        const auto t0 = std::chrono::steady_clock::now();
        float sinkCost = 0.0f;
        for (int it = 0; it < kIters; ++it) {
            table->EvaluateMulti(ctx, mRes);
            float best = 1e30f;
            for (uint32_t i = 0u; i < mRes.Count; ++i) {
                const auto r = dbs[i]->Query(q);
                if (r.Valid && r.Cost < best) best = r.Cost;
            }
            sinkCost += best;
        }
        const auto t1 = std::chrono::steady_clock::now();
        g_TrackAllocs.store(false, std::memory_order_relaxed);
        const double avgUs = std::chrono::duration<double, std::micro>(t1 - t0).count() / static_cast<double>(kIters);
        const size_t allocs = g_AllocCount.load(std::memory_order_relaxed);
        std::printf("[BENCH] M64B-D1.1 MultiDB4: avgQuery=%.2fus allocs=%zu sink=%.3f\n", avgUs, allocs, sinkCost);
        CHECK(allocs == 0u);
        CHECK(avgUs <= 80.0);
    }

    void RunCrowdBenchmark(bool fullBench) {
        const size_t actorCount = fullBench ? 500u : 64u;
        const int frameCount = fullBench ? 20 : 10;

        auto rig = BuildTestRig();
        auto walk = BuildMovingClip("CrowdWalk", 2.0f, 0.0f, 1.0f);
        auto run = BuildMovingClip("CrowdRun", 5.0f, 0.0f, 1.0f);
        const std::string rigSig = SkeletonDefinition::ComputeSignature(rig->GetBones());
        PoseSearchSchemaDefinition schema = PoseSearchSchemaDefinition::CreateDefaultPastFutureSchema("pelvis", "foot_l", "foot_r");

        PoseSearchDatabaseDefinition dA; dA.Id = "CW"; dA.Name = "CW"; dA.SkeletonRef = "inline"; dA.CompatibilitySignature = rigSig; dA.ClipRefs = { "CrowdWalk" };
        PoseSearchDatabaseDefinition dB; dB.Id = "CR"; dB.Name = "CR"; dB.SkeletonRef = "inline"; dB.CompatibilitySignature = rigSig; dB.ClipRefs = { "CrowdRun" };
        std::shared_ptr<PoseSearchDatabase> dbA, dbB;
        std::string err;
        CHECK(PoseSearchDatabase::BuildFromClipsWithSchema(dA, schema, *rig, { walk }, dbA, &err));
        CHECK(PoseSearchDatabase::BuildFromClipsWithSchema(dB, schema, *rig, { run }, dbB, &err));
        PoseSearchNormalizationStats stats{};
        CHECK(PoseSearchNormalizationSet::ComputeSharedStats({ dbA, dbB }, stats, &err));
        CHECK(dbA->ReNormalizeWithSharedStats(stats, &err));
        CHECK(dbB->ReNormalizeWithSharedStats(stats, &err));

        ChooserTableDefinition cDef;
        cDef.Id = "cht-crowd"; cDef.Name = "CHT_Crowd"; cDef.MultiSelect = true;
        cDef.Rows = {
            { "W", 10, ChooserResultKind::PoseSearchDatabase, "CW", {}, {}, 0.0f },
            { "R", 10, ChooserResultKind::PoseSearchDatabase, "CR", {}, {}, 0.0f }
        };
        auto cTable = ChooserTable::Compile(cDef, &err);

        AnimatorControllerDefinition ctrlDef;
        ctrlDef.Id = "ctrl-crowd"; ctrlDef.Name = "Ctrl_Crowd"; ctrlDef.EntryStateId = "st-mm";
        StateDefinition st; st.Id = "st-mm"; st.Name = "MM"; st.NodeType = AnimationNodeType::MotionMatching; st.MotionAssetRef = "CW"; st.Loop = true;
        StateDefinition stR; stR.Id = "st-r"; stR.Name = "RunRef"; stR.NodeType = AnimationNodeType::Clip; stR.MotionAssetRef = "CrowdRun"; stR.Loop = true;
        ctrlDef.States = { st, stR };
        ControllerCompileExtras extras;
        extras.PoseSearchDatabases["CW"] = dbA;
        extras.PoseSearchDatabases["CR"] = dbB;
        extras.ChooserTables["CHT_Crowd"] = cTable;
        std::unordered_map<std::string, std::shared_ptr<const AnimationClip>> clips{ { "CrowdWalk", walk }, { "CrowdRun", run } };
        auto prog = CompiledControllerProgram::Compile(ctrlDef, rig, clips, &err, &extras);
        CHECK(prog != nullptr);
        if (!prog) return;
        auto mutProg = std::make_shared<CompiledControllerProgram>(*prog);
        CompiledChooserNode cn; cn.Name = "CHT_Crowd"; cn.Table = cTable; cn.BoundDatabases = { dbA, dbB };
        mutProg->ChooserNodes.push_back(cn);

        Scene scene;
        for (size_t i = 0; i < actorCount; ++i) {
            auto e = scene.CreateEntity("Actor_" + std::to_string(i));
            e.GetComponent<TransformComponent>().Translation = glm::vec3(static_cast<float>(i % 25u) * 2.0f, 0.0f, static_cast<float>(i / 25u) * 2.0f);
            auto& traj = e.AddComponent<MotionTrajectoryComponent>();
            traj.HasExternalIntent = true;
            traj.DesiredVelocity = glm::vec3(0.0f, 0.0f, (i % 2u == 0u) ? 2.0f : 5.0f);
            auto& ac = e.AddComponent<AnimatorComponent>();
            ac.AnimatorInstance = MakeAnimator(rig, mutProg);
            ac.AnimatorInstance->GetStateMachine()->GetMutableInstanceState().ConfigureMotionMatchBlendStack(4u, BlendStackCurveMode::SmoothStep);
        }

        const bool startedJobs = !JobSystem::IsInitialized();
        if (startedJobs) {
            JobSystem::Init();
        }
        // Warmup 1 tick
        scene.OnRuntimeStart();
        scene.OnUpdateRuntime(Timestep(1.0f / 60.0f));
        const auto t0 = std::chrono::steady_clock::now();
        for (int f = 0; f < frameCount; ++f) {
            scene.OnUpdateRuntime(Timestep(1.0f / 60.0f));
        }
        const auto t1 = std::chrono::steady_clock::now();
        scene.OnRuntimeStop();
        const uint32_t workers = JobSystem::GetTotalThreadCount();
        if (startedJobs) {
            JobSystem::Shutdown();
        }
        const double msPerFrame = std::chrono::duration<double, std::milli>(t1 - t0).count() / static_cast<double>(frameCount);
        std::printf("[BENCH] M64B-D1.1 Crowd(%zu actors x %d frames, threads=%u): %.3f ms/frame\n",
                    actorCount, frameCount, workers, msPerFrame);
        if (fullBench) {
            CHECK(msPerFrame <= 2.0);
        }
    }

} // namespace

int main(int argc, char** argv) {
    bool crowdBench = false;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--crowd-bench") == 0) crowdBench = true;
    }

    TestInteractionAssetCookLintKDAndCoordinator();
    TestNetworkedProxyParity();
    TestMultiDBJointQueryLatencyAndZeroAlloc();
    RunCrowdBenchmark(crowdBench);

    if (g_Failures == 0) {
        std::printf("[PASS] KiteM64BInteractionAndParityTests\n");
        return 0;
    }
    std::fprintf(stderr, "[FAIL] KiteM64BInteractionAndParityTests: %d failure(s)\n", g_Failures);
    return 1;
}
