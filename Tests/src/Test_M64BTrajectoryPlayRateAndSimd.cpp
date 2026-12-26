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
#include <Kite/Animator.hpp>
#include <Kite/CompiledControllerProgram.hpp>
#include <Kite/ComponentCodec.hpp>
#include <Kite/LocomotionWarping.hpp>
#include <Kite/OffsetRootBone.hpp>
#include <Kite/PoseSearchDatabase.hpp>
#include <Kite/PoseSearchPCAPQ.hpp>
#include <Kite/PoseSearchSIMD.hpp>
#include <Kite/PoseSearchSchema.hpp>
#include <Kite/PropertyReflection.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneCharacterBridge.hpp>
#include <Kite/SceneComponentCodec.hpp>
#include <Kite/ScriptModule.hpp>
#include <Kite/ScriptableEntity.hpp>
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
#include <memory>
#include <new>
#include <string>
#include <unordered_map>
#include <vector>

static_assert(Kite::KITE_SCRIPT_ABI_VERSION == 5, "M64B must preserve KITE_SCRIPT_ABI_VERSION == 5");

namespace {
    std::atomic<bool> g_TrackAllocs{ false };
    std::atomic<size_t> g_AllocCount{ 0u };
}

void* operator new(std::size_t size) {
    if (g_TrackAllocs.load(std::memory_order_relaxed)) {
        g_AllocCount.fetch_add(1u, std::memory_order_relaxed);
    }
    if (void* p = std::malloc(size ? size : 1u)) return p;
    throw std::bad_alloc{};
}

void operator delete(void* p) noexcept {
    std::free(p);
}

void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}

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

    uint32_t XorShift32(uint32_t& s) noexcept {
        uint32_t x = s ? s : 0x6D2B79F5u;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        s = x;
        return x;
    }

    float RandSigned(uint32_t& s) noexcept {
        return (static_cast<float>(XorShift32(s) & 0x00FFFFFFu) / static_cast<float>(0x00800000u)) - 1.0f;
    }

    std::shared_ptr<Skeleton> BuildTestRig() {
        SkeletonDefinition def;
        def.Id = "skel-m64b-w2";
        def.Name = "M64B_W2_Rig";
        Bone root; root.Name = "pelvis"; root.ParentID = -1; root.LocalTransform = glm::mat4(1.0f);
        Bone fl;   fl.Name = "foot_l";   fl.ParentID = 0;  fl.LocalTransform = glm::translate(glm::mat4(1.0f), glm::vec3(-0.15f, -0.9f, 0.0f));
        Bone fr;   fr.Name = "foot_r";   fr.ParentID = 0;  fr.LocalTransform = glm::translate(glm::mat4(1.0f), glm::vec3(0.15f, -0.9f, 0.0f));
        def.Bones = { root, fl, fr };
        def.CompatibilitySignature = SkeletonDefinition::ComputeSignature(def.Bones);
        return BuildAnimationSkeleton(def);
    }

    std::shared_ptr<AnimationClip> BuildSpeedClip(const std::string& name, float speedZ, float dur = 1.0f) {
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
            rootCh.Positions.push_back({ t, glm::vec3(0.0f, 0.9f, speedZ * t) });
            rootCh.Rotations.push_back({ t, glm::quat(1.0f, 0.0f, 0.0f, 0.0f) });
            rootCh.Scales.push_back({ t, glm::vec3(1.0f) });
        }
        clip->AddChannel(rootCh);
        return clip;
    }

    void TestMotionTrajectoryComponent() {
        Scene scene;
        auto ent = scene.CreateEntity("TrajActor");
        auto& tc = ent.GetComponent<TransformComponent>();
        tc.Translation = glm::vec3(0.0f);
        tc.Rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        auto& traj = ent.AddComponent<MotionTrajectoryComponent>();
        traj.GroundAccel = 12.0f;
        traj.GroundDecel = 16.0f;
        traj.StrafeMode = false;
        traj.HasExternalIntent = true;
        traj.DesiredVelocity = glm::vec3(0.0f, 0.0f, 4.0f);
        traj.DesiredFacing = glm::vec3(0.0f, 0.0f, 1.0f);

        // Reflection registration check.
        const TypeDescriptor* desc = ReflectionRegistry::Get().FindType("MotionTrajectoryComponent");
        CHECK(desc != nullptr);
        if (desc) {
            CHECK(desc->Properties.size() >= 10u);
        }

        // YAML round-trip check via ComponentCodecRegistry.
        traj.GroundAccel = 19.5f;
        traj.StrafeMode = true;
        traj.FutureHorizon2 = 0.95f;
        const auto codecReg = ComponentCodecRegistry::Get().FindCodec("MotionTrajectoryComponent");
        CHECK(codecReg != nullptr && codecReg->Codec != nullptr);
        ComponentPropertyTree tree;
        ComponentWriteContext wctx{ scene.GetRegistry(), static_cast<entt::entity>(ent), {} };
        CHECK(codecReg && codecReg->Codec && codecReg->Codec->WritePropertyTree(wctx, tree));
        auto ent2 = scene.CreateEntity("TrajActorCopy");
        ComponentReadContext rctx{ scene.GetRegistry(), static_cast<entt::entity>(ent2), {} };
        CHECK(codecReg && codecReg->Codec && codecReg->Codec->ReadPropertyTree(rctx, tree));
        CHECK(ent2.HasComponent<MotionTrajectoryComponent>());
        if (ent2.HasComponent<MotionTrajectoryComponent>()) {
            const auto& t2 = ent2.GetComponent<MotionTrajectoryComponent>();
            CHECK(std::abs(t2.GroundAccel - 19.5f) < 1e-4f);
            CHECK(t2.StrafeMode);
            CHECK(std::abs(t2.FutureHorizon2 - 0.95f) < 1e-4f);
        }

        // Steady-state simulation & zero-alloc check.
        traj.StrafeMode = false;
        constexpr float dt = 1.0f / 60.0f;
        for (int i = 0; i < 60; ++i) {
            tc.Translation.z += 4.0f * dt;
            EvaluateMotionTrajectoryStep(traj, tc.Translation, glm::vec2(0.0f, 1.0f),
                                         glm::vec3(0.0f, 0.0f, 4.0f), glm::vec3(0.0f, 0.0f, 4.0f),
                                         glm::vec3(0.0f, 0.0f, 1.0f), dt);
        }
        CHECK(traj.TrajectoryValid);
        CHECK(traj.HistoryCount >= 10u);
        CHECK(traj.PastPosXZ[0].y < -1.0f);   // Past -0.6s is behind actor (-Z)
        CHECK(traj.FuturePosXZ[2].y > 2.5f);  // Future +0.8s is ahead of actor (+Z)

        // Zero-alloc check across 30 updates.
        g_AllocCount.store(0u, std::memory_order_relaxed);
        g_TrackAllocs.store(true, std::memory_order_relaxed);
        for (int i = 0; i < 30; ++i) {
            tc.Translation.z += 4.0f * dt;
            EvaluateMotionTrajectoryStep(traj, tc.Translation, glm::vec2(0.0f, 1.0f),
                                         glm::vec3(0.0f, 0.0f, 4.0f), glm::vec3(0.0f, 0.0f, 4.0f),
                                         glm::vec3(0.0f, 0.0f, 1.0f), dt);
            PoseSearchQuery q{};
            traj.PopulateQuery(q);
            (void)q;
        }
        g_TrackAllocs.store(false, std::memory_order_relaxed);
        CHECK(g_AllocCount.load(std::memory_order_relaxed) == 0u);

        // Teleport reset check via exported Scene discontinuity notification.
        scene.NotifyTransformDiscontinuity(static_cast<entt::entity>(ent));
        CHECK(!traj.TrajectoryValid);
        CHECK(traj.HistoryCount == 0u);
        std::printf("[INFO] MotionTrajectoryComponent: YAML round-trip, Past/Future convergence, 0 allocs, teleport reset OK\n");
    }

    void TestDynamicPlayRateWarping() {
        auto rig = BuildTestRig();
        const std::string rigSig = SkeletonDefinition::ComputeSignature(rig->GetBones());
        auto clip = BuildSpeedClip("Run4ms", 4.0f, 1.0f);

        PoseSearchSchemaDefinition schema = PoseSearchSchemaDefinition::CreateDefaultPastFutureSchema("pelvis", "foot_l", "foot_r");
        PoseSearchDatabaseDefinition dbDef;
        dbDef.Id = "psdb-pr"; dbDef.Name = "PSDB_PR"; dbDef.SkeletonRef = "inline";
        dbDef.CompatibilitySignature = rigSig; dbDef.ClipRefs = { "Run4ms" };
        std::shared_ptr<PoseSearchDatabase> db;
        std::string err;
        CHECK(PoseSearchDatabase::BuildFromClipsWithSchema(dbDef, schema, *rig, { clip }, db, &err));
        if (!db) return;

        AnimatorControllerDefinition ctrlDef;
        ctrlDef.Id = "ctrl-pr"; ctrlDef.Name = "Ctrl_PR"; ctrlDef.EntryStateId = "st-mm";
        StateDefinition st; st.Id = "st-mm"; st.Name = "MM"; st.NodeType = AnimationNodeType::MotionMatching; st.MotionAssetRef = "PSDB_PR"; st.Loop = true;
        ctrlDef.States.push_back(st);
        ControllerCompileExtras extras;
        extras.PoseSearchDatabases["PSDB_PR"] = db;
        std::unordered_map<std::string, std::shared_ptr<const AnimationClip>> clips{ { "Run4ms", clip } };
        auto prog = CompiledControllerProgram::Compile(ctrlDef, rig, clips, &err, &extras);
        CHECK(prog != nullptr);
        if (!prog) return;

        AnimatorInstanceState inst;
        inst.Initialize(prog);
        inst.ConfigureMotionMatchPlayRateWarping(true, 0.80f, 1.25f, 20.0f);
        CHECK(inst.IsMotionMatchPlayRateWarpingEnabled());

        // Speed = 8.0 m/s vs 4.0 m/s clip -> clamped to 1.25f.
        inst.SetMotionMatchGroundSpeed(8.0f);
        for (int i = 0; i < 40; ++i) inst.StepFixed(1.0f / 60.0f);
        CHECK(std::abs(inst.GetMotionMatchActivePlayRate() - 1.25f) < 0.02f);

        // Speed = 1.0 m/s vs 4.0 m/s clip -> clamped to 0.80f.
        inst.SetMotionMatchGroundSpeed(1.0f);
        for (int i = 0; i < 40; ++i) inst.StepFixed(1.0f / 60.0f);
        CHECK(std::abs(inst.GetMotionMatchActivePlayRate() - 0.80f) < 0.02f);

        // Disable -> snaps cleanly back to 1.0f.
        inst.ConfigureMotionMatchPlayRateWarping(false);
        CHECK(std::abs(inst.GetMotionMatchActivePlayRate() - 1.0f) < 1e-5f);
        std::printf("[INFO] Dynamic PlayRate Warping: clamp [0.80, 1.25], smooth converge, disable->1.0 OK\n");
    }

    void TestBranchInAndEventTags() {
        auto rig = BuildTestRig();
        const std::string rigSig = SkeletonDefinition::ComputeSignature(rig->GetBones());
        auto clipA = BuildSpeedClip("ClipA", 2.0f, 1.0f);
        auto clipB = BuildSpeedClip("ClipB", 2.0f, 1.0f);

        // Put BranchIn on ClipB [0.4..0.6] and Event("FootPlant") on ClipB [0.7..0.9].
        PoseSearchWindowDefinition wBranch;
        wBranch.Id = "w-bi"; wBranch.Kind = PoseSearchWindowKind::BranchIn;
        wBranch.StartTime = 0.4f; wBranch.EndTime = 0.6f;
        PoseSearchWindowDefinition wEvent;
        wEvent.Id = "w-ev"; wEvent.Kind = PoseSearchWindowKind::Event;
        wEvent.StartTime = 0.7f; wEvent.EndTime = 0.9f; wEvent.Tag = "FootPlant";
        clipB->SetPoseSearchWindows({ wBranch, wEvent });

        // Also verify AnimationAssetCodec round-trip for PoseSearchWindowKind::Event.
        const auto tmpPath = std::filesystem::temp_directory_path() / "kite_m64b_evnt_clip.kiteasset";
        AnimationClipDefinition cDef;
        cDef.Id = "clip-evnt"; cDef.Name = "ClipEvnt"; cDef.SkeletonRef = "inline";
        cDef.CompatibilitySignature = rigSig; cDef.Duration = 1.0f; cDef.FrameRate = 30.0f;
        cDef.PoseSearchWindows = { wBranch, wEvent };
        CHECK(AnimationAssetCodec::SaveAnimationClipInline(tmpPath.string(), cDef));
        AnimationClipDefinition cLoaded;
        CHECK(AnimationAssetCodec::LoadAnimationClip(tmpPath.string(), cLoaded));
        CHECK(cLoaded.PoseSearchWindows.size() == 2u);
        if (cLoaded.PoseSearchWindows.size() == 2u) {
            CHECK(cLoaded.PoseSearchWindows[1].Kind == PoseSearchWindowKind::Event);
            CHECK(cLoaded.PoseSearchWindows[1].Tag == "FootPlant");
        }

        PoseSearchSchemaDefinition schema = PoseSearchSchemaDefinition::CreateDefaultPastFutureSchema("pelvis", "foot_l", "foot_r");
        PoseSearchDatabaseDefinition dbDef;
        dbDef.Id = "psdb-ev"; dbDef.Name = "PSDB_EV"; dbDef.SkeletonRef = "inline";
        dbDef.CompatibilitySignature = rigSig; dbDef.SampleRate = 20.0f;
        dbDef.ClipRefs = { "ClipA", "ClipB" };
        std::shared_ptr<PoseSearchDatabase> db;
        std::string err;
        CHECK(PoseSearchDatabase::BuildFromClipsWithSchema(dbDef, schema, *rig, { clipA, clipB }, db, &err));
        if (!db) return;

        // KTDC EVNT round-trip.
        std::vector<uint8_t> ktdcBytes;
        CHECK(db->SerializeToKTDC({}, ktdcBytes, &err));
        std::shared_ptr<PoseSearchDatabase> dbRt;
        CHECK(PoseSearchDatabase::DeserializeFromKTDC(ktdcBytes, dbRt, &err) && dbRt != nullptr);
        if (!dbRt) return;

        const uint32_t footPlantHash = HashPoseSearchTag("FootPlant");
        CHECK(footPlantHash != 0u);

        // 1. BranchInOnly selects ClipB [0.4..0.6] across KDTree, Linear, and PCA_PQ.
        PoseSearchQuery qBI{};
        qBI.UsePoseFeatures = true;
        qBI.BranchInOnly = true;
        const PoseSearchResult rLinBI = dbRt->QueryLinear(qBI);
        const PoseSearchResult rKdBI = dbRt->Query(qBI);
        CHECK(rLinBI.Valid && rKdBI.Valid);
        CHECK(rLinBI.ClipIndex == 1u && rLinBI.SampleTime >= 0.39f && rLinBI.SampleTime <= 0.61f);
        CHECK(rKdBI.ClipIndex == 1u && rKdBI.SampleTime >= 0.39f && rKdBI.SampleTime <= 0.61f);

        // 2. RequireEventTag("FootPlant") selects ClipB [0.7..0.9] and populates EventCost.
        PoseSearchQuery qEv{};
        qEv.UsePoseFeatures = true;
        qEv.DesiredEventTagHash = footPlantHash;
        qEv.EventCostBias = -1.5f;
        qEv.RequireEventTag = true;
        PoseSearchCostBreakdown bd{};
        const PoseSearchResult rKdEv = dbRt->Query(qEv, UINT32_MAX, 0.0f, &bd);
        const PoseSearchResult rLinEv = dbRt->QueryLinear(qEv);
        CHECK(rKdEv.Valid && rLinEv.Valid);
        CHECK(rKdEv.ClipIndex == 1u && rKdEv.SampleTime >= 0.69f && rKdEv.SampleTime <= 0.91f);
        CHECK(rLinEv.ClipIndex == 1u && rLinEv.SampleTime >= 0.69f && rLinEv.SampleTime <= 0.91f);
        CHECK(std::abs(bd.EventCost - (-1.5f)) < 1e-4f);

        // 3. PCA_PQ parity with RequireEventTag & BranchInOnly.
        CHECK(dbRt->BuildPCAPQIndex(&err));
        const PoseSearchResult rPqBI = dbRt->Query(qBI);
        const PoseSearchResult rPqEv = dbRt->Query(qEv);
        CHECK(rPqBI.Valid && rPqBI.ClipIndex == 1u && rPqBI.SampleTime >= 0.39f && rPqBI.SampleTime <= 0.61f);
        CHECK(rPqEv.Valid && rPqEv.ClipIndex == 1u && rPqEv.SampleTime >= 0.69f && rPqEv.SampleTime <= 0.91f);
        std::printf("[INFO] BranchIn & EventTag & EVNT KTDC parity OK (hash=0x%08x)\n", footPlantHash);
    }

    void TestSIMDParityAndBench(bool fullBench) {
        // 1. Numeric parity across dims 1..64 (Scalar vs SSE2 vs AVX2).
        uint32_t rng = 0x12345678u;
        alignas(32) std::array<float, 64> a{}, b{}, m{};
        for (uint32_t dim = 1u; dim <= 64u; ++dim) {
            for (uint32_t i = 0u; i < dim; ++i) {
                a[i] = RandSigned(rng) * 4.0f;
                b[i] = RandSigned(rng) * 4.0f;
                m[i] = ((XorShift32(rng) & 1u) != 0u) ? 1.0f : 0.0f;
            }
            SetForcedPoseSearchSIMDMode(0);
            const float sU = ComputeL2SqSIMD(a.data(), b.data(), dim);
            const float sM = ComputeMaskedL2SqSIMD(a.data(), b.data(), m.data(), dim);

            SetForcedPoseSearchSIMDMode(1);
            const float eU = ComputeL2SqSIMD(a.data(), b.data(), dim);
            const float eM = ComputeMaskedL2SqSIMD(a.data(), b.data(), m.data(), dim);

            SetForcedPoseSearchSIMDMode(2);
            const float xU = ComputeL2SqSIMD(a.data(), b.data(), dim);
            const float xM = ComputeMaskedL2SqSIMD(a.data(), b.data(), m.data(), dim);

            const auto relClose = [](float ref, float got) {
                return std::abs(ref - got) <= 1e-5f * std::max(1.0f, std::abs(ref));
            };
            CHECK(relClose(sU, eU));
            CHECK(relClose(sM, eM));
            CHECK(relClose(sU, xU));
            CHECK(relClose(sM, xM));
        }
        SetForcedPoseSearchSIMDMode(-1);
        const PoseSearchSIMDMode activeMode = GetActivePoseSearchSIMDMode();
        std::printf("[INFO] PoseSearch SIMD active mode=%u (0=Scalar,1=SSE2,2=AVX2), parity OK dims 1..64\n",
                    static_cast<unsigned>(activeMode));

        // 2. Micro-benchmark: Scalar vs active SIMD on tight 32-dim L2 batch.
        const uint32_t N = fullBench ? 20000u : 2048u;
        const uint32_t dim = 32u;
        std::vector<float> db(static_cast<size_t>(N) * dim, 0.0f);
        for (auto& v : db) v = RandSigned(rng) * 2.0f;
        alignas(32) std::array<float, 32> q{};
        for (auto& v : q) v = RandSigned(rng) * 2.0f;

        std::vector<float> dists(N, 0.0f);
        auto benchL2 = [&](int mode, int iters, volatile float& sink) -> double {
            SetForcedPoseSearchSIMDMode(mode);
            const auto t0 = std::chrono::steady_clock::now();
            float best = 1e30f;
            for (int it = 0; it < iters; ++it) {
                ComputeL2SqBatchSIMD(db.data(), N, dim, q.data(), dists.data());
                for (uint32_t i = 0u; i < N; ++i) {
                    if (dists[i] < best) best = dists[i];
                }
            }
            const auto t1 = std::chrono::steady_clock::now();
            sink = best;
            return std::chrono::duration<double, std::milli>(t1 - t0).count();
        };
        volatile float sinkS = 0.0f, sinkV = 0.0f;
        const int iters = fullBench ? 200 : 40;
        const double msScalar = benchL2(0, iters, sinkS);
        const double msSimd = benchL2(-1, iters, sinkV);
        const double speedup = (msSimd > 1e-6) ? (msScalar / msSimd) : 1.0;
        std::printf("[INFO] SIMD L2 Scan (N=%u dim=32 iters=%d): scalar=%.3fms simd=%.3fms speedup=%.2fx\n",
                    N, iters, msScalar, msSimd, speedup);
#ifdef NDEBUG
        CHECK(std::abs(sinkS - sinkV) <= 1e-5f * std::max(1.0f, std::abs(sinkS)));
        if (activeMode != PoseSearchSIMDMode::Scalar) {
            CHECK(speedup >= 1.5);
        }
#endif

        // 3. Zero-alloc Query() check on real PoseSearchDatabase.
        auto rig = BuildTestRig();
        const std::string rigSig = SkeletonDefinition::ComputeSignature(rig->GetBones());
        auto clip = BuildSpeedClip("BenchClip", 3.0f, 1.0f);
        PoseSearchSchemaDefinition schema = PoseSearchSchemaDefinition::CreateDefaultPastFutureSchema("pelvis", "foot_l", "foot_r");
        PoseSearchDatabaseDefinition dbDef;
        dbDef.Id = "psdb-qalloc"; dbDef.Name = "PSDB_QAlloc"; dbDef.SkeletonRef = "inline";
        dbDef.CompatibilitySignature = rigSig; dbDef.ClipRefs = { "BenchClip" };
        std::shared_ptr<PoseSearchDatabase> realDb;
        std::string err;
        CHECK(PoseSearchDatabase::BuildFromClipsWithSchema(dbDef, schema, *rig, { clip }, realDb, &err));
        if (realDb) {
            PoseSearchQuery pq{};
            g_AllocCount.store(0u, std::memory_order_relaxed);
            g_TrackAllocs.store(true, std::memory_order_relaxed);
            for (int i = 0; i < 64; ++i) {
                (void)realDb->Query(pq, 0u, 0.2f);
            }
            g_TrackAllocs.store(false, std::memory_order_relaxed);
            CHECK(g_AllocCount.load(std::memory_order_relaxed) == 0u);
        }

        // 4. Optional heavy PCA_PQ benchmark (100K entries, recall@10 >= 0.98).
        if (fullBench) {
            const uint32_t pqN = 100000u;
            const uint32_t pqDim = 32u;
            std::vector<float> feats(static_cast<size_t>(pqN) * pqDim, 0.0f);
            std::vector<PoseSearchEntry> entries(pqN);
            for (uint32_t i = 0u; i < pqN; ++i) {
                entries[i].ClipIndex = i % 64u;
                entries[i].SampleTime = static_cast<float>(i % 30u) * 0.033f;
                entries[i].ClipDuration = 1.0f;
                // Generate clustered manifold data matching real locomotion poses.
                const uint32_t c = i % 16u;
                for (uint32_t d = 0u; d < pqDim; ++d) {
                    const float center = ((c * 13u + d * 7u) % 29u) * 0.12f - 1.7f;
                    feats[static_cast<size_t>(i) * pqDim + d] = center + RandSigned(rng) * 0.35f;
                }
            }
            PoseSearchPCAPQConfig pqCfg{};
            pqCfg.CoarseClusters = 256u;
            pqCfg.ProbeClusters = 8u;
            pqCfg.RerankTopK = 64u;
            pqCfg.MaxTrainingSamples = 4096u;
            PoseSearchPCAPQIndex pqIdx;
            const auto b0 = std::chrono::steady_clock::now();
            CHECK(pqIdx.Build(feats, pqN, pqDim, pqCfg, &err));
            const auto b1 = std::chrono::steady_clock::now();
            const double buildMs = std::chrono::duration<double, std::milli>(b1 - b0).count();

            constexpr uint32_t kNumQueries = 200u;
            uint32_t hitsAt10 = 0u;
            double totalQueryUs = 0.0;
            for (uint32_t qi = 0u; qi < kNumQueries; ++qi) {
                const uint32_t qSrc = (qi * 499u) % pqN;
                std::array<float, 32> qv{};
                for (uint32_t d = 0u; d < pqDim; ++d) {
                    qv[d] = feats[static_cast<size_t>(qSrc) * pqDim + d] + RandSigned(rng) * 0.08f;
                }
                const auto qt0 = std::chrono::steady_clock::now();
                const PoseSearchResult pqRes = pqIdx.Query(qv.data(), nullptr, entries.data(), feats.data(), pqN, UINT32_MAX, 0.0f, 0.0f);
                const auto qt1 = std::chrono::steady_clock::now();
                totalQueryUs += std::chrono::duration<double, std::micro>(qt1 - qt0).count();

                // Check if pqRes is within exact Top-10.
                uint32_t betterCount = 0u;
                for (uint32_t i = 0u; i < pqN; ++i) {
                    const float d = ComputeL2SqSIMD(feats.data() + static_cast<size_t>(i) * pqDim, qv.data(), pqDim);
                    if (d + 1e-5f < pqRes.Cost) ++betterCount;
                    if (betterCount >= 10u) break;
                }
                if (pqRes.Valid && betterCount < 10u) ++hitsAt10;
            }
            const double recall10 = static_cast<double>(hitsAt10) / static_cast<double>(kNumQueries);
            const double avgQueryUs = totalQueryUs / static_cast<double>(kNumQueries);
            std::printf("[INFO] PCA_PQ 100K Bench: build=%.1fms avgQuery=%.2fus recall@10=%.3f bytes=%llu\n",
                        buildMs, avgQueryUs, recall10, static_cast<unsigned long long>(pqIdx.GetStats().ResidentBytes));
            CHECK(recall10 >= 0.98);
        }
    }

    void TestMotionMatchDistanceMatching() {
        auto rig = BuildTestRig();
        auto stopClip = BuildSpeedClip("StopClip", 2.0f, 1.0f);
        AnimationFloatCurve stopCurve;
        stopCurve.Id = "dist-stop";
        stopCurve.Name = "Distance";
        stopCurve.Keys = { { 0.0f, -2.0f }, { 0.5f, -1.0f }, { 1.0f, 0.0f } };
        stopClip->SetCurves({ stopCurve });

        auto startClip = BuildSpeedClip("StartClip", 3.0f, 1.0f);
        AnimationFloatCurve startCurve;
        startCurve.Id = "dist-start";
        startCurve.Name = "Distance";
        startCurve.Keys = { { 0.0f, 0.0f }, { 1.0f, 3.0f } };
        startClip->SetCurves({ startCurve });

        auto plainClip = BuildSpeedClip("PlainClip", 2.0f, 1.0f);

        PoseSearchSchemaDefinition schema = PoseSearchSchemaDefinition::CreateDefaultPastFutureSchema("pelvis", "foot_l", "foot_r");

        auto runCase = [&](const std::shared_ptr<AnimationClip>& clip, bool expectMatched,
                           DistanceMatchMode mode, float distVal, double& outTimeAfter) {
            PoseSearchDatabaseDefinition dbDef;
            dbDef.Id = "db-dm-" + clip->GetName();
            dbDef.Name = dbDef.Id;
            dbDef.SkeletonRef = "rig";
            dbDef.CompatibilitySignature = SkeletonDefinition::ComputeSignature(rig->GetBones());
            dbDef.SampleRate = 30.0f;
            dbDef.PelvisBoneName = "pelvis";
            dbDef.LeftFootBoneName = "foot_l";
            dbDef.RightFootBoneName = "foot_r";
            dbDef.ClipRefs = { clip->GetName() };
            PoseSearchClipMetadata meta;
            meta.LoopOverride = PoseSearchLoopOverride::ForceNonLoop;
            dbDef.ClipMetadata.push_back(meta);
            std::shared_ptr<PoseSearchDatabase> db;
            std::string err;
            CHECK(PoseSearchDatabase::BuildFromClipsWithSchema(dbDef, schema, *rig, { clip }, db, &err));
            if (!db) return;

            AnimatorControllerDefinition ctrlDef;
            ctrlDef.Id = "ctrl-dm-" + clip->GetName();
            ctrlDef.Name = ctrlDef.Id;
            ctrlDef.CompatibilitySignature = dbDef.CompatibilitySignature;
            StateDefinition st;
            st.Id = "st-mm";
            st.Name = "MM";
            st.NodeType = AnimationNodeType::MotionMatching;
            st.MotionAssetRef = dbDef.Name;
            st.Loop = false;
            ctrlDef.EntryStateId = st.Id;
            ctrlDef.States.push_back(st);

            ControllerCompileExtras extras;
            extras.PoseSearchDatabases[dbDef.Name] = db;
            auto prog = CompiledControllerProgram::Compile(ctrlDef, rig, { { clip->GetName(), clip } }, &err, &extras);
            CHECK(prog != nullptr);
            if (!prog) return;

            AnimatorInstanceState inst;
            inst.Initialize(prog);
            inst.ConfigureMotionMatchBlendStack(4u, BlendStackCurveMode::Quintic);
            PoseSearchQuery q{};
            inst.SetMotionMatchQuery(q);
            inst.StepFixed(1.0f / 60.0f); // Acquire clip on top layer
            inst.ConfigureMotionMatchDistanceMatching(mode, distVal, "Distance", 0.25f, 3.0f);
            bool sawMatched = false;
            for (int i = 0; i < 12; ++i) {
                inst.StepFixed(1.0f / 60.0f);
                sawMatched |= inst.WasLastMotionMatchDistanceMatched();
            }
            CHECK(sawMatched == expectMatched);
            outTimeAfter = inst.GetMotionMatchActiveTime();
        };

        double stopT = 0.0;
        runCase(stopClip, true, DistanceMatchMode::ToTarget, 1.0f, stopT);
        CHECK(stopT >= 0.40 && stopT <= 0.60);

        // Verify ToTarget honors minPlayRate (0.35f) and never freezes when matchedT < prevT.
        double stopAdvanceT = 0.0;
        {
            PoseSearchDatabaseDefinition dbDef;
            dbDef.Id = "db-dm-stop-minrate";
            dbDef.Name = dbDef.Id;
            dbDef.SkeletonRef = "rig";
            dbDef.CompatibilitySignature = SkeletonDefinition::ComputeSignature(rig->GetBones());
            dbDef.SampleRate = 30.0f;
            dbDef.PelvisBoneName = "pelvis";
            dbDef.LeftFootBoneName = "foot_l";
            dbDef.RightFootBoneName = "foot_r";
            dbDef.ClipRefs = { stopClip->GetName() };
            PoseSearchClipMetadata meta;
            meta.LoopOverride = PoseSearchLoopOverride::ForceNonLoop;
            dbDef.ClipMetadata.push_back(meta);
            std::shared_ptr<PoseSearchDatabase> db;
            std::string err;
            CHECK(PoseSearchDatabase::BuildFromClipsWithSchema(dbDef, schema, *rig, { stopClip }, db, &err));
            if (db) {
                AnimatorControllerDefinition ctrlDef;
                ctrlDef.Id = "ctrl-dm-stop-minrate";
                ctrlDef.Name = ctrlDef.Id;
                ctrlDef.CompatibilitySignature = dbDef.CompatibilitySignature;
                StateDefinition st;
                st.Id = "st-mm";
                st.Name = "MM";
                st.NodeType = AnimationNodeType::MotionMatching;
                st.MotionAssetRef = dbDef.Name;
                st.Loop = false;
                ctrlDef.EntryStateId = st.Id;
                ctrlDef.States.push_back(st);

                ControllerCompileExtras extras;
                extras.PoseSearchDatabases[dbDef.Name] = db;
                auto prog = CompiledControllerProgram::Compile(ctrlDef, rig, { { stopClip->GetName(), stopClip } }, &err, &extras);
                CHECK(prog != nullptr);
                if (prog) {
                    AnimatorInstanceState inst;
                    inst.Initialize(prog);
                    inst.ConfigureMotionMatchBlendStack(4u, BlendStackCurveMode::Quintic);
                    inst.SetMotionMatchQuery(PoseSearchQuery{});
                    inst.StepFixed(1.0f / 60.0f);
                    // First push time forward to ~0.50s (stopDist = 1.0m -> -1.0m on curve)
                    inst.ConfigureMotionMatchDistanceMatching(DistanceMatchMode::ToTarget, 1.0f, "Distance", 0.35f, 3.0f);
                    for (int i = 0; i < 12; ++i) {
                        inst.StepFixed(1.0f / 60.0f);
                    }
                    const double beforeBehindT = inst.GetMotionMatchActiveTime();
                    // Now pass a larger stop distance (1.8m -> matchedT = 0.1s < prevT ~0.5s)
                    inst.ConfigureMotionMatchDistanceMatching(DistanceMatchMode::ToTarget, 1.8f, "Distance", 0.35f, 3.0f);
                    for (int i = 0; i < 12; ++i) {
                        inst.StepFixed(1.0f / 60.0f);
                    }
                    stopAdvanceT = inst.GetMotionMatchActiveTime();
                    CHECK(stopAdvanceT > beforeBehindT + 0.05);
                }
            }
        }

        double startT = 0.0;
        runCase(startClip, true, DistanceMatchMode::AdvanceByDistance, 0.05f, startT);
        CHECK(startT > 0.15);

        double plainT = 0.0;
        runCase(plainClip, false, DistanceMatchMode::ToTarget, 1.0f, plainT);
        CHECK(plainT > 0.05);
    }

    void TestLocomotionFeelUpgrades() {
        // 1. OffsetRootBoneMode::Accumulate preserves offset while Release decays it.
        {
            SkeletonDefinition def;
            def.Id = "skel-orb-mode";
            def.Name = "ORB_Mode_Rig";
            Bone root; root.Name = "root"; root.ParentID = -1; root.LocalTransform = glm::mat4(1.0f);
            Bone pelvis; pelvis.Name = "pelvis"; pelvis.ParentID = 0; pelvis.LocalTransform = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 1.0f, 0.0f));
            def.Bones = { root, pelvis };
            auto rig = BuildAnimationSkeleton(def);
            const std::vector<size_t> evalOrder = { 0u, 1u };

            OffsetRootBoneConfig cfgRel;
            cfgRel.Enabled = true;
            cfgRel.Mode = OffsetRootBoneMode::Release;
            cfgRel.MaxTranslationOffset = 0.50f;
            cfgRel.MaxYawOffsetRadians = 1.0f;
            cfgRel.TranslationReleaseRate = 6.0f;
            cfgRel.YawReleaseRate = 6.0f;

            OffsetRootBoneConfig cfgAcc = cfgRel;
            cfgAcc.Mode = OffsetRootBoneMode::Accumulate;

            OffsetRootBoneRuntimeState stRel, stAcc;
            OffsetRootBoneInput initIn{};
            initIn.ActorWorldPosD = glm::dvec3(0.0);
            initIn.ActorWorldMatrix = glm::mat4(1.0f);
            initIn.IsGrounded = true;

            AnimationPose poseRel, poseAcc;
            poseRel.Resize(2u); poseAcc.Resize(2u);
            CHECK(OffsetRootBoneSolver::Solve(poseRel, *rig, evalOrder, cfgRel, initIn, 1.0f / 60.0f, stRel));
            CHECK(OffsetRootBoneSolver::Solve(poseAcc, *rig, evalOrder, cfgAcc, initIn, 1.0f / 60.0f, stAcc));

            OffsetRootBoneInput stepIn = initIn;
            stepIn.RootMotionLocalTranslation = glm::vec3(0.20f, 0.0f, 0.0f);
            stepIn.RootMotionYawRadians = 0.40f;
            CHECK(OffsetRootBoneSolver::Solve(poseRel, *rig, evalOrder, cfgRel, stepIn, 1.0f / 60.0f, stRel));
            CHECK(OffsetRootBoneSolver::Solve(poseAcc, *rig, evalOrder, cfgAcc, stepIn, 1.0f / 60.0f, stAcc));

            OffsetRootBoneInput holdIn = initIn;
            for (int i = 0; i < 12; ++i) {
                CHECK(OffsetRootBoneSolver::Solve(poseRel, *rig, evalOrder, cfgRel, holdIn, 1.0f / 60.0f, stRel));
                CHECK(OffsetRootBoneSolver::Solve(poseAcc, *rig, evalOrder, cfgAcc, holdIn, 1.0f / 60.0f, stAcc));
            }
            CHECK(std::abs(stAcc.OffsetWorldXZ.x - 0.20f) < 1e-4f);
            CHECK(std::abs(stAcc.OffsetYawRadians - 0.40f) < 1e-4f);
            CHECK(std::abs(stRel.OffsetWorldXZ.x) < 0.08f);
            CHECK(std::abs(stRel.OffsetYawRadians) < 0.16f);
        }

        // 2. LocomotionWarpingInput::ActiveClipSpeed overrides ReferenceClipSpeed for StrideWarping.
        {
            auto rig = BuildTestRig();
            const std::vector<size_t> evalOrder = { 0u, 1u, 2u };
            LocomotionWarpingConfig cfg;
            cfg.Enabled = true;
            cfg.PelvisBoneName = "pelvis";
            cfg.ReferenceClipSpeed = 5.0f;
            cfg.MinStrideScale = 0.65f;
            cfg.MaxStrideScale = 1.35f;
            cfg.StrideWeight = 1.0f;
            cfg.SpeedSmoothRate = 0.0f;
            cfg.EnableFootLocking = false;

            LocomotionWarpingInput inLegacy{};
            inLegacy.GroundVelocityWorld = glm::vec3(0.0f, 0.0f, 1.5f);
            inLegacy.IsGrounded = true;
            inLegacy.ActiveClipSpeed = 0.0f; // Fallback to ReferenceClipSpeed (5.0)
            LocomotionWarpingRuntimeState stLegacy;
            AnimationPose poseLegacy;
            poseLegacy.Resize(3u);
            CHECK(LocomotionWarpingSolver::Solve(poseLegacy, *rig, evalOrder, cfg, inLegacy, 1.0f / 60.0f, stLegacy));
            CHECK(std::abs(stLegacy.SmoothedStrideScale - 0.65f) < 1e-3f);

            LocomotionWarpingInput inLive = inLegacy;
            inLive.ActiveClipSpeed = 1.5f; // Matches actual ground speed -> strideScale == 1.0
            LocomotionWarpingRuntimeState stLive;
            AnimationPose poseLive;
            poseLive.Resize(3u);
            CHECK(LocomotionWarpingSolver::Solve(poseLive, *rig, evalOrder, cfg, inLive, 1.0f / 60.0f, stLive));
            CHECK(std::abs(stLive.SmoothedStrideScale - 1.0f) < 1e-3f);

            // Stationary clip speed (stop tail / idle) avoids compression.
            LocomotionWarpingInput inStop = inLegacy;
            inStop.ActiveClipSpeed = 0.08f;
            LocomotionWarpingRuntimeState stStop;
            AnimationPose poseStop;
            poseStop.Resize(3u);
            CHECK(LocomotionWarpingSolver::Solve(poseStop, *rig, evalOrder, cfg, inStop, 1.0f / 60.0f, stStop));
            CHECK(std::abs(stStop.SmoothedStrideScale - 1.0f) < 1e-3f);
        }

        // 3. MotionTrajectoryComponent GroundFriction decelerates smoothly and faster than linear-only.
        {
            MotionTrajectoryComponent tNoFric;
            tNoFric.GroundAccel = 8.5f;
            tNoFric.GroundDecel = 8.0f;
            tNoFric.GroundFriction = 0.0f;

            MotionTrajectoryComponent tFric = tNoFric;
            tFric.GroundFriction = 6.0f;

            const glm::vec3 curVel(0.0f, 0.0f, 5.0f);
            const glm::vec3 stopVel(0.0f);
            EvaluateMotionTrajectoryStep(tNoFric, glm::vec3(0.0f), glm::vec2(0.0f, 1.0f), curVel, stopVel, glm::vec3(0.0f, 0.0f, 1.0f), 1.0f / 60.0f);
            EvaluateMotionTrajectoryStep(tFric, glm::vec3(0.0f), glm::vec2(0.0f, 1.0f), curVel, stopVel, glm::vec3(0.0f, 0.0f, 1.0f), 1.0f / 60.0f);

            CHECK(tFric.TrajectoryValid && tNoFric.TrajectoryValid);
            CHECK(std::isfinite(tFric.FutureVelXZ[0].y) && std::isfinite(tFric.FutureVelXZ[1].y) && std::isfinite(tFric.FutureVelXZ[2].y));
            CHECK(tFric.FutureVelXZ[0].y < tNoFric.FutureVelXZ[0].y);
            CHECK(tFric.FutureVelXZ[0].y >= tFric.FutureVelXZ[1].y);
            CHECK(tFric.FutureVelXZ[1].y >= tFric.FutureVelXZ[2].y);
            CHECK(tFric.FutureVelXZ[2].y >= 0.0f);
        }
    }

    void TestUE5ParityBlendProfileAndSplitOffsetRoot() {
        // 1. OffsetRootBone split TranslationMode (Release + HalfLife) vs RotationMode (Accumulate).
        {
            SkeletonDefinition def;
            def.Id = "skel-orb-split";
            def.Name = "ORB_Split_Rig";
            Bone root; root.Name = "root"; root.ParentID = -1; root.LocalTransform = glm::mat4(1.0f);
            Bone pelvis; pelvis.Name = "pelvis"; pelvis.ParentID = 0; pelvis.LocalTransform = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 1.0f, 0.0f));
            def.Bones = { root, pelvis };
            auto rig = BuildAnimationSkeleton(def);
            const std::vector<size_t> evalOrder = { 0u, 1u };

            OffsetRootBoneConfig cfg;
            cfg.Enabled = true;
            cfg.UseSplitModes = true;
            cfg.TranslationMode = OffsetRootBoneMode::Release;
            cfg.RotationMode = OffsetRootBoneMode::Accumulate;
            cfg.TranslationHalfLife = 0.10f;
            cfg.SpeedReleaseScale = 0.0f;
            cfg.MaxTranslationOffset = 0.50f;
            cfg.MaxYawOffsetRadians = 1.0f;

            OffsetRootBoneRuntimeState st;
            OffsetRootBoneInput initIn{};
            initIn.ActorWorldPosD = glm::dvec3(0.0);
            initIn.ActorWorldMatrix = glm::mat4(1.0f);
            initIn.IsGrounded = true;

            AnimationPose pose;
            pose.Resize(2u);
            CHECK(OffsetRootBoneSolver::Solve(pose, *rig, evalOrder, cfg, initIn, 1.0f / 60.0f, st));

            OffsetRootBoneInput seedIn = initIn;
            seedIn.RootMotionLocalTranslation = glm::vec3(0.20f, 0.0f, 0.0f);
            seedIn.RootMotionYawRadians = 0.40f;
            CHECK(OffsetRootBoneSolver::Solve(pose, *rig, evalOrder, cfg, seedIn, 1.0f / 60.0f, st));

            // Advance 5 more ticks (6 total ticks = 0.10s == 1 half-life).
            for (int i = 0; i < 5; ++i) {
                CHECK(OffsetRootBoneSolver::Solve(pose, *rig, evalOrder, cfg, initIn, 1.0f / 60.0f, st));
            }
            CHECK(st.OffsetWorldXZ.x >= 0.085f && st.OffsetWorldXZ.x <= 0.115f);
            CHECK(std::abs(st.OffsetYawRadians - 0.40f) < 1e-4f);
        }

        // 2. MotionMatchBlendStack per-bone profile time scale retention & weight separation.
        {
            MotionMatchBlendStack stack;
            stack.Configure(6u, BlendStackCurveMode::Quintic);
            stack.SetMaxProfileTimeScale(2.0f);
            bool overflow = false;
            stack.PushLayer(0, 0, 0.0, 0.0f, true, false, 0u, overflow);
            stack.PushLayer(1, 1, 0.0, 0.20f, true, false, 0u, overflow);

            stack.Step(0.10f, 1.0f, nullptr, nullptr);
            CHECK(stack.GetActiveLayerCount() == 2u);
            std::array<float, 4> wFast{}, wSlow{};
            stack.ComputeWeightsForTimeScale(0.5f, wFast.data(), 4u);
            stack.ComputeWeightsForTimeScale(2.0f, wSlow.data(), 4u);
            CHECK(wFast[1] >= 0.99f);
            CHECK(wSlow[1] < 0.25f);

            // Past scalar blend duration (0.20s) but below max profile duration (0.40s): keep layer 0!
            stack.Step(0.12f, 1.0f, nullptr, nullptr);
            CHECK(stack.GetActiveLayerCount() == 2u);

            // Past max profile duration (0.42s > 0.40s): prune layer 0 cleanly.
            stack.Step(0.22f, 1.0f, nullptr, nullptr);
            CHECK(stack.GetActiveLayerCount() == 1u);
        }

        // 3. AnimatorInstanceState::SetMotionMatchBlendProfile resolves bone scales cleanly.
        {
            auto rig = BuildTestRig();
            auto clipA = BuildSpeedClip("ProfClipA", 1.0f, 1.0f);
            auto clipB = BuildSpeedClip("ProfClipB", 3.0f, 1.0f);
            PoseSearchSchemaDefinition schema = PoseSearchSchemaDefinition::CreateDefaultPastFutureSchema("pelvis", "foot_l", "foot_r");
            PoseSearchDatabaseDefinition dbDef;
            dbDef.Id = "db-prof"; dbDef.Name = "DB_Prof"; dbDef.SkeletonRef = "rig";
            dbDef.CompatibilitySignature = SkeletonDefinition::ComputeSignature(rig->GetBones());
            dbDef.ClipRefs = { "ProfClipA", "ProfClipB" };
            std::shared_ptr<PoseSearchDatabase> db;
            std::string err;
            CHECK(PoseSearchDatabase::BuildFromClipsWithSchema(dbDef, schema, *rig, { clipA, clipB }, db, &err));
            if (db) {
                AnimatorControllerDefinition ctrlDef;
                ctrlDef.Id = "ctrl-prof"; ctrlDef.Name = "Ctrl_Prof";
                ctrlDef.CompatibilitySignature = dbDef.CompatibilitySignature;
                StateDefinition st;
                st.Id = "st-mm"; st.Name = "MM"; st.NodeType = AnimationNodeType::MotionMatching;
                st.MotionAssetRef = dbDef.Name; st.Loop = true;
                ctrlDef.EntryStateId = st.Id;
                ctrlDef.States.push_back(st);
                ControllerCompileExtras extras;
                extras.PoseSearchDatabases[dbDef.Name] = db;
                auto prog = CompiledControllerProgram::Compile(ctrlDef, rig, { { "ProfClipA", clipA }, { "ProfClipB", clipB } }, &err, &extras);
                CHECK(prog != nullptr);
                if (prog) {
                    AnimatorInstanceState inst;
                    inst.Initialize(prog);
                    inst.SetMotionMatchBlendProfile({ { "pelvis", 1.8f }, { "foot_l", 0.6f }, { "foot_r", 0.6f } });
                    CHECK(inst.HasMotionMatchBlendProfile());
                    PoseSearchQuery q{};
                    inst.SetMotionMatchQuery(q);
                    inst.StepFixed(1.0f / 60.0f);
                    const auto& pose = inst.GetCurrentPose();
                    CHECK(pose.GetBoneCount() == rig->GetBoneCount());
                    for (const auto& bt : pose.Transforms) {
                        CHECK(std::isfinite(bt.Translation.x) && std::isfinite(bt.Translation.y) && std::isfinite(bt.Translation.z));
                        CHECK(std::isfinite(bt.Rotation.w) && std::isfinite(bt.Rotation.x) && std::isfinite(bt.Rotation.y) && std::isfinite(bt.Rotation.z));
                    }
                    inst.ClearMotionMatchBlendProfile();
                    CHECK(!inst.HasMotionMatchBlendProfile());
                }
            }
        }

        // 4. OffsetRootBone unclamped yaw (<0) & ClampToTranslationVelocity ratio cap.
        {
            SkeletonDefinition def;
            def.Id = "skel-orb-unclamped";
            def.Name = "ORB_Unclamped_Rig";
            Bone root; root.Name = "root"; root.ParentID = -1; root.LocalTransform = glm::mat4(1.0f);
            Bone pelvis; pelvis.Name = "pelvis"; pelvis.ParentID = 0; pelvis.LocalTransform = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 1.0f, 0.0f));
            def.Bones = { root, pelvis };
            auto rig = BuildAnimationSkeleton(def);
            const std::vector<size_t> evalOrder = { 0u, 1u };

            OffsetRootBoneConfig cfg;
            cfg.Enabled = true;
            cfg.UseSplitModes = true;
            cfg.TranslationMode = OffsetRootBoneMode::Accumulate;
            cfg.RotationMode = OffsetRootBoneMode::Accumulate;
            cfg.MaxTranslationOffset = 0.50f;
            cfg.MaxYawOffsetRadians = -1.0f; // Unlimited (UE5.4 Max Rotation Error = -1.0)
            cfg.ClampToTranslationVelocity = true;
            cfg.TranslationSpeedRatio = 0.5f;

            OffsetRootBoneRuntimeState st;
            OffsetRootBoneInput initIn{};
            initIn.ActorWorldPosD = glm::dvec3(0.0);
            initIn.ActorWorldMatrix = glm::mat4(1.0f);
            initIn.GroundVelocityWorld = glm::vec3(0.0f, 0.0f, 0.4f); // velCap = 0.4 * 0.5 = 0.20m
            initIn.IsGrounded = true;

            AnimationPose pose;
            pose.Resize(2u);
            CHECK(OffsetRootBoneSolver::Solve(pose, *rig, evalOrder, cfg, initIn, 1.0f / 60.0f, st));

            OffsetRootBoneInput stepIn = initIn;
            stepIn.RootMotionLocalTranslation = glm::vec3(0.45f, 0.0f, 0.0f);
            stepIn.RootMotionYawRadians = 1.50f;
            CHECK(OffsetRootBoneSolver::Solve(pose, *rig, evalOrder, cfg, stepIn, 1.0f / 60.0f, st));
            CHECK(std::abs(st.OffsetYawRadians - 1.50f) < 1e-4f);
            CHECK(std::abs(glm::length(st.OffsetWorldXZ) - 0.20f) < 1e-3f);
        }

        // 5. MotionTrajectoryComponent UseSeparateBrakingFriction stops purely linearly when BrakingFriction == 0.
        {
            MotionTrajectoryComponent tSep;
            tSep.GroundAccel = 8.0f;
            tSep.GroundDecel = 15.0f;
            tSep.GroundFriction = 5.0f;
            tSep.UseSeparateBrakingFriction = true;
            tSep.BrakingFriction = 0.0f;

            MotionTrajectoryComponent tComb = tSep;
            tComb.UseSeparateBrakingFriction = false;

            const glm::vec3 curVel(0.0f, 0.0f, 5.0f);
            const glm::vec3 stopVel(0.0f);
            EvaluateMotionTrajectoryStep(tSep, glm::vec3(0.0f), glm::vec2(0.0f, 1.0f), curVel, stopVel, glm::vec3(0.0f, 0.0f, 1.0f), 1.0f / 60.0f);
            EvaluateMotionTrajectoryStep(tComb, glm::vec3(0.0f), glm::vec2(0.0f, 1.0f), curVel, stopVel, glm::vec3(0.0f, 0.0f, 1.0f), 1.0f / 60.0f);

            CHECK(std::abs(tSep.FutureVelXZ[0].y - 2.0f) < 0.06f);
            CHECK(tComb.FutureVelXZ[0].y < tSep.FutureVelXZ[0].y - 0.25f);
        }

        // 3. Antiparallel 180-degree reversal matches right-handed Y-up glm::angleAxis(yaw, +Y).
        {
            MotionTrajectoryComponent tPos;
            tPos.GroundAccel = 8.0f;
            tPos.GroundDecel = 15.0f;
            tPos.GroundFriction = 5.0f;
            tPos.MaxTurnRateDegPerSec = 360.0f;
            tPos.PivotTurnRateDegPerSec = 360.0f;
            tPos.IsPivoting = true;
            tPos.FutureHorizon0 = 0.25f;
            tPos.FutureHorizon1 = 0.50f;
            tPos.FutureHorizon2 = 0.80f;
            tPos.TurnTieBreakSign = 1.0f;

            MotionTrajectoryComponent tNeg = tPos;
            tNeg.TurnTieBreakSign = -1.0f;

            const glm::vec2 fwdMinusX(-1.0f, 0.0f);
            const glm::vec3 curVel(-1.5f, 0.0f, 0.0f);
            const glm::vec3 desiredVel(5.0f, 0.0f, 0.0f);
            const glm::vec3 desiredFace(1.0f, 0.0f, 0.0f);

            EvaluateMotionTrajectoryStep(tPos, glm::vec3(0.0f), fwdMinusX, curVel, desiredVel, desiredFace, 1.0f / 60.0f);
            EvaluateMotionTrajectoryStep(tNeg, glm::vec3(0.0f), fwdMinusX, curVel, desiredVel, desiredFace, 1.0f / 60.0f);

            // For worldFwd=(-1,0), right=(0,+1), so +yaw (through world +Z) maps to local.x > 0.
            CHECK(tPos.FutureFacingXZ[0].x > 0.1f);
            CHECK(tNeg.FutureFacingXZ[0].x < -0.1f);
        }
    }

} // namespace

int main(int argc, char** argv) {
    bool fullBench = false;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--full-bench") == 0) fullBench = true;
    }
    TestMotionTrajectoryComponent();
    TestDynamicPlayRateWarping();
    TestMotionMatchDistanceMatching();
    TestLocomotionFeelUpgrades();
    TestUE5ParityBlendProfileAndSplitOffsetRoot();
    TestBranchInAndEventTags();
    TestSIMDParityAndBench(fullBench);

    if (g_Failures == 0) {
        std::printf("[PASS] KiteM64BTrajectoryPlayRateAndSimdTests\n");
        return 0;
    }
    std::fprintf(stderr, "[FAIL] KiteM64BTrajectoryPlayRateAndSimdTests: %d failure(s)\n", g_Failures);
    return 1;
}
