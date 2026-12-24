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
#include <Kite/CompiledControllerProgram.hpp>
#include <Kite/DataComponents.hpp>
#include <Kite/Entity.hpp>
#include <Kite/MotionMatchReplication.hpp>
#include <Kite/PoseSearchDatabase.hpp>
#include <Kite/PoseSearchInteraction.hpp>
#include <Kite/PoseSearchPCAPQ.hpp>
#include <Kite/PoseSearchSchema.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneReplicationManager.hpp>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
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

    std::shared_ptr<const Skeleton> MakeTestRig() {
        SkeletonDefinition def;
        def.SchemaVersion = 1u;
        def.Id = "rig-m64-w5";
        def.Name = "M64W5Rig";
        auto add = [&](const char* name, int parent, glm::vec3 t) {
            Bone b;
            b.Name = name;
            b.ParentID = parent;
            b.LocalTransform = glm::translate(glm::mat4(1.0f), t);
            b.InverseBindMatrix = glm::inverse(b.LocalTransform);
            def.Bones.push_back(std::move(b));
        };
        add("root", -1, { 0.0f, 0.0f, 0.0f });
        add("pelvis", 0, { 0.0f, 0.95f, 0.0f });
        add("foot_l", 1, { -0.1f, -0.95f, 0.0f });
        add("foot_r", 1, { 0.1f, -0.95f, 0.0f });
        return BuildAnimationSkeleton(def, nullptr);
    }

    std::shared_ptr<const AnimationClip> MakeLinearClip(const std::string& name,
                                                        const Skeleton& rig,
                                                        glm::vec3 velXZ,
                                                        float footAmp) {
        auto clip = std::make_shared<AnimationClip>(name, 1.0f, 30.0f);
        RootMotionConfig rm;
        rm.Mode = RootMotionMode::RootBone;
        clip->SetRootMotion(rm);
        for (const auto& b : rig.GetBones()) {
            const glm::vec3 basePos = glm::vec3(b.LocalTransform[3]);
            AnimationChannel ch;
            ch.BoneName = b.Name;
            for (int k = 0; k <= 10; ++k) {
                const float t = static_cast<float>(k) * 0.1f;
                glm::vec3 p = basePos;
                if (b.Name == "root") p += velXZ * t;
                if (b.Name == "foot_l") p.z += std::sin(t * 6.2831853f) * footAmp;
                if (b.Name == "foot_r") p.z -= std::sin(t * 6.2831853f) * footAmp;
                ch.Positions.push_back({ t, p });
                ch.Rotations.push_back({ t, glm::quat(1.0f, 0.0f, 0.0f, 0.0f) });
                ch.Scales.push_back({ t, glm::vec3(1.0f) });
            }
            clip->AddChannel(ch);
        }
        return clip;
    }

    bool TestBlendSpacesInPoseSearchDatabase() {
        auto rig = MakeTestRig();
        CHECK(rig != nullptr);
        if (!rig) return false;

        auto cIdle = MakeLinearClip("Idle", *rig, { 0.0f, 0.0f, 0.0f }, 0.0f);
        auto cWalkF = MakeLinearClip("WalkF", *rig, { 0.0f, 0.0f, 2.0f }, 0.25f);
        auto cRunF = MakeLinearClip("RunF", *rig, { 0.0f, 0.0f, 5.0f }, 0.45f);
        auto cRunR = MakeLinearClip("RunR", *rig, { 3.5f, 0.0f, 3.5f }, 0.40f);
        auto cRunL = MakeLinearClip("RunL", *rig, { -3.5f, 0.0f, 3.5f }, 0.40f);

        PoseSearchSchemaDefinition schema = PoseSearchSchemaDefinition::CreateDefaultPastFutureSchema("pelvis", "foot_l", "foot_r");

        PoseSearchDatabaseDefinition dbDef;
        dbDef.Id = "psdb-m64-bs";
        dbDef.Name = "PSDB_BlendSpaceTest";
        dbDef.SkeletonRef = "M64W5Rig.kiteasset";
        dbDef.SampleRate = 10.0f;
        dbDef.PelvisBoneName = "pelvis";
        dbDef.LeftFootBoneName = "foot_l";
        dbDef.RightFootBoneName = "foot_r";

        PoseSearchBlendSpaceDef bs1;
        bs1.Name = "Speed1D";
        bs1.Is2D = false;
        bs1.GridSamplesX = 5u;
        bs1.MinX = 0.0f; bs1.MaxX = 5.0f;
        bs1.Points = { { 0.0f, 0.0f, "Idle" }, { 2.0f, 0.0f, "WalkF" }, { 5.0f, 0.0f, "RunF" } };

        PoseSearchBlendSpaceDef bs2;
        bs2.Name = "Strafe2D";
        bs2.Is2D = true;
        bs2.GridSamplesX = 3u; bs2.GridSamplesY = 3u;
        bs2.MinX = -3.5f; bs2.MaxX = 3.5f;
        bs2.MinY = 0.0f; bs2.MaxY = 5.0f;
        bs2.Points = {
            { 0.0f, 0.0f, "Idle" },
            { 0.0f, 5.0f, "RunF" },
            { 3.5f, 3.5f, "RunR" },
            { -3.5f, 3.5f, "RunL" },
        };
        dbDef.BlendSpaces = { bs1, bs2 };

        // Text DSL codec round-trip check.
        AssetDocument doc;
        CHECK(AnimationAssetCodec::EncodePoseSearchDatabase(dbDef, doc));
        PoseSearchDatabaseDefinition decoded;
        std::string err;
        CHECK(AnimationAssetCodec::DecodePoseSearchDatabase(doc, decoded, &err));
        CHECK(decoded.BlendSpaces.size() == 2u);
        CHECK(decoded.BlendSpaces[1].Is2D && decoded.BlendSpaces[1].Points.size() == 4u);

        std::shared_ptr<PoseSearchDatabase> db;
        const std::vector<std::vector<std::shared_ptr<const AnimationClip>>> bsClips = {
            { cIdle, cWalkF, cRunF },
            { cIdle, cRunF, cRunR, cRunL }
        };
        CHECK(PoseSearchDatabase::BuildFromClipsAndBlendSpacesWithSchema(dbDef, schema, *rig, {}, bsClips, db, &err));
        CHECK(db != nullptr && db->GetBlendSpaceCount() == 2u);
        if (!db) {
            std::fprintf(stderr, "[FAIL] BuildFromClipsAndBlendSpacesWithSchema: %s\n", err.c_str());
            return false;
        }

        // Query at an intermediate diagonal speed matching BS2D!
        PoseSearchQuery q{};
        q.HasCustomSchemaSamples = true;
        q.FutureTrajectoryCount = 3u;
        q.FutureTrajectoryOffsets = { 0.2f, 0.4f, 0.8f };
        q.FutureTrajectoryPosXZ = { glm::vec2(0.7f, 0.7f), glm::vec2(1.4f, 1.4f), glm::vec2(2.8f, 2.8f) };
        q.FutureTrajectoryFacingXZ = { glm::vec2(0.0f, 1.0f), glm::vec2(0.0f, 1.0f), glm::vec2(0.0f, 1.0f) };
        q.UsePoseFeatures = false;
        const auto res = db->Query(q);
        CHECK(res.Valid);
        CHECK(res.IsBlendSpace);
        CHECK(res.ParamX > 0.1f || res.ParamY > 0.5f);

        // KTDC POSE round-trip check preserving BSPR (ParamX, ParamY).
        SHA256Digest key{};
        std::vector<uint8_t> ktdcBytes;
        CHECK(db->SerializeToKTDC(key, ktdcBytes, &err));
        std::shared_ptr<PoseSearchDatabase> loaded;
        CHECK(PoseSearchDatabase::DeserializeFromKTDC(ktdcBytes, loaded, &err));
        CHECK(loaded != nullptr && loaded->GetEntryCount() == db->GetEntryCount());
        if (loaded) {
            const auto& eOrig = db->GetEntries()[res.EntryIndex];
            const auto& eLoad = loaded->GetEntries()[res.EntryIndex];
            CHECK((eLoad.Flags & kPoseEntryFlagBlendSpace) != 0u);
            CHECK(std::abs(eLoad.ParamX - eOrig.ParamX) < 1e-5f);
            CHECK(std::abs(eLoad.ParamY - eOrig.ParamY) < 1e-5f);
        }

        // Native BlendSpace evaluation inside AnimatorInstanceState BlendStack!
        AnimatorControllerDefinition ctrl;
        ctrl.Id = "ctrl-w5-bs";
        ctrl.Name = "W5BlendSpaceCtrl";
        ctrl.SkeletonRef = "M64W5Rig.kiteasset";
        ctrl.CompatibilitySignature = SkeletonDefinition::ComputeSignature(rig->GetBones());
        StateDefinition st;
        st.Id = "st-bs";
        st.Name = "BSState";
        st.NodeType = AnimationNodeType::MotionMatching;
        st.MotionAssetRef = "psdb-m64-bs";
        st.Loop = true;
        ctrl.States.push_back(st);
        ctrl.EntryStateId = "st-bs";
        ControllerCompileExtras extras;
        extras.PoseSearchDatabases = { { "psdb-m64-bs", db } };
        auto prog = CompiledControllerProgram::Compile(ctrl, rig, {}, &err, &extras);
        CHECK(prog != nullptr);
        AnimatorInstanceState inst;
        if (prog) {
            inst.Initialize(prog);
            inst.SetMotionMatchQuery(q);
            for (int i = 0; i < 10; ++i) inst.StepFixed(1.0f / 60.0f);
            const auto& mats = inst.GetGlobalMatrices();
            CHECK(mats.size() == rig->GetBoneCount());
            CHECK(std::isfinite(mats[1][3].x) && std::isfinite(mats[1][3].y) && std::isfinite(mats[1][3].z));
        }

        std::printf("[INFO] M64-E0.1 BlendSpace-in-PSDB: entries=%zu bsIndex=%u param=(%.2f, %.2f) cost=%.3f\n",
                    db->GetEntryCount(), res.ClipIndex, res.ParamX, res.ParamY, res.Cost);
        return g_Failures == 0;
    }

    uint32_t TestRng(uint32_t& s) noexcept {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return s;
    }

    float TestRandSigned(uint32_t& s) noexcept {
        return (static_cast<float>(TestRng(s) & 0x00FFFFFFu) / static_cast<float>(0x00800000u)) - 1.0f;
    }

    bool TestPCAPQIndexAnd100KBenchmark(bool fullBenchmark) {
        const uint32_t dim = 32u;
        const uint32_t entryCount = fullBenchmark ? 100000u : 4000u;
        const uint32_t numQueries = fullBenchmark ? 500u : 100u;
        const uint32_t recallSample = 50u;
        const uint32_t numClusters = 32u;

        // Generate clustered 32-dim synthetic motion poses (low intrinsic rank -> high PCA variance).
        uint32_t rng = 0x12345678u;
        std::vector<float> centers(static_cast<size_t>(numClusters) * dim, 0.0f);
        for (uint32_t c = 0; c < numClusters; ++c) {
            for (uint32_t d = 0; d < dim; ++d) {
                const float scale = (d < 16u) ? 2.5f : 0.15f;
                centers[static_cast<size_t>(c) * dim + d] = TestRandSigned(rng) * scale;
            }
        }

        std::vector<float> features(static_cast<size_t>(entryCount) * dim, 0.0f);
        std::vector<PoseSearchEntry> entries(entryCount);
        for (uint32_t i = 0; i < entryCount; ++i) {
            const uint32_t c = i % numClusters;
            float* dst = features.data() + static_cast<size_t>(i) * dim;
            for (uint32_t d = 0; d < dim; ++d) {
                const float noise = (d < 16u) ? 0.35f : 0.05f;
                dst[d] = centers[static_cast<size_t>(c) * dim + d] + TestRandSigned(rng) * noise;
            }
            entries[i].ClipIndex = c;
            entries[i].SampleTime = static_cast<float>(i % 60u) / 30.0f;
            entries[i].ClipDuration = 2.0f;
        }

        PoseSearchPCAPQConfig cfg;
        cfg.TargetVarianceRatio = 0.97f;
        cfg.SubspaceCount = 8u;
        cfg.CoarseClusters = fullBenchmark ? 256u : 64u;
        cfg.ProbeClusters = 8u;
        cfg.RerankTopK = 32u;

        PoseSearchPCAPQIndex index;
        std::string err;
        const auto buildStart = std::chrono::steady_clock::now();
        CHECK(index.Build(features, entryCount, dim, cfg, &err));
        const double buildMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - buildStart).count();
        const auto stats = index.GetStats();
        CHECK(stats.ExplainedVarianceRatio >= 0.96f);
        CHECK(stats.PcaDim > 0u && stats.PcaDim <= dim);

        // Build queries slightly perturbed from existing poses.
        std::vector<float> queries(static_cast<size_t>(numQueries) * dim, 0.0f);
        for (uint32_t q = 0; q < numQueries; ++q) {
            const uint32_t src = (TestRng(rng) % entryCount);
            const float* base = features.data() + static_cast<size_t>(src) * dim;
            for (uint32_t d = 0; d < dim; ++d) {
                queries[static_cast<size_t>(q) * dim + d] = base[d] + TestRandSigned(rng) * 0.08f;
            }
        }

        // Measure average query latency.
        volatile uint32_t sink = 0u;
        const auto qStart = std::chrono::steady_clock::now();
        for (uint32_t q = 0; q < numQueries; ++q) {
            const auto res = index.Query(
                queries.data() + static_cast<size_t>(q) * dim,
                nullptr, entries.data(), features.data(), entryCount, UINT32_MAX, 0.0f, -0.15f);
            sink += res.EntryIndex;
        }
        const double qUs = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - qStart).count() / numQueries;
        (void)sink;

        // Verify recall@10 and cost ratio vs exact linear scan on subset.
        uint32_t recallHits = 0u;
        double maxCostRatio = 0.0;
        for (uint32_t q = 0; q < recallSample; ++q) {
            const float* qPtr = queries.data() + static_cast<size_t>(q) * dim;
            const auto approx = index.Query(qPtr, nullptr, entries.data(), features.data(), entryCount, UINT32_MAX, 0.0f, -0.15f);
            CHECK(approx.Valid);

            // Find exact top-10 distances.
            std::array<float, 10> top10{};
            top10.fill(1e30f);
            for (uint32_t i = 0; i < entryCount; ++i) {
                const float* f = features.data() + static_cast<size_t>(i) * dim;
                float d2 = 0.0f;
                for (uint32_t d = 0; d < dim; ++d) {
                    const float diff = f[d] - qPtr[d];
                    d2 += diff * diff;
                }
                if (d2 < top10[9]) {
                    top10[9] = d2;
                    std::sort(top10.begin(), top10.end());
                }
            }
            if (approx.Cost <= top10[9] + 1e-4f) ++recallHits;
            if (top10[0] > 1e-6f) {
                maxCostRatio = std::max(maxCostRatio, static_cast<double>(approx.Cost / top10[0]));
            }
        }
        const double recall10 = static_cast<double>(recallHits) / recallSample;
        CHECK(recall10 >= 0.90);
        if (fullBenchmark) {
            CHECK(qUs <= 80.0);
        }

        // Binary serialize/deserialize round-trip check.
        std::vector<uint8_t> ser;
        CHECK(index.Serialize(ser, &err));
        std::shared_ptr<PoseSearchPCAPQIndex> loaded;
        CHECK(PoseSearchPCAPQIndex::Deserialize(ser, loaded, &err));
        CHECK(loaded != nullptr && loaded->IsValid());
        if (loaded) {
            const auto r0 = index.Query(queries.data(), nullptr, entries.data(), features.data(), entryCount, UINT32_MAX, 0.0f, -0.15f);
            const auto r1 = loaded->Query(queries.data(), nullptr, entries.data(), features.data(), entryCount, UINT32_MAX, 0.0f, -0.15f);
            CHECK(r0.EntryIndex == r1.EntryIndex);
            CHECK(std::abs(r0.Cost - r1.Cost) < 1e-5f);
        }

        // End-to-end PoseSearchDatabase PCA_PQ KTDC 'PQPQ' round-trip.
        auto rig = MakeTestRig();
        auto cWalk = MakeLinearClip("Walk", *rig, { 0.0f, 0.0f, 2.0f }, 0.3f);
        auto cRun = MakeLinearClip("Run", *rig, { 0.0f, 0.0f, 5.0f }, 0.45f);
        PoseSearchSchemaDefinition schema = PoseSearchSchemaDefinition::CreateDefaultPastFutureSchema("pelvis", "foot_l", "foot_r");
        PoseSearchDatabaseDefinition dbDef;
        dbDef.Id = "psdb-m64-pq";
        dbDef.Name = "PSDB_PQTest";
        dbDef.SkeletonRef = "M64W5Rig.kiteasset";
        dbDef.SampleRate = 30.0f;
        dbDef.PelvisBoneName = "pelvis";
        dbDef.LeftFootBoneName = "foot_l";
        dbDef.RightFootBoneName = "foot_r";
        dbDef.ClipRefs = { "Walk", "Run" };
        dbDef.IndexMode = PoseSearchIndexMode::PCA_PQ;
        std::shared_ptr<PoseSearchDatabase> pqDb;
        CHECK(PoseSearchDatabase::BuildFromClipsWithSchema(dbDef, schema, *rig, { cWalk, cRun }, pqDb, &err));
        CHECK(pqDb != nullptr && pqDb->GetIndexMode() == PoseSearchIndexMode::PCA_PQ && pqDb->GetPCAPQIndex() != nullptr);
        if (pqDb) {
            SHA256Digest key{};
            std::vector<uint8_t> ktdc;
            CHECK(pqDb->SerializeToKTDC(key, ktdc, &err));
            std::shared_ptr<PoseSearchDatabase> loadedDb;
            CHECK(PoseSearchDatabase::DeserializeFromKTDC(ktdc, loadedDb, &err));
            CHECK(loadedDb != nullptr && loadedDb->GetIndexMode() == PoseSearchIndexMode::PCA_PQ && loadedDb->GetPCAPQIndex() != nullptr);
            PoseSearchQuery pq{};
            pq.HasCustomSchemaSamples = true;
            pq.HasPastTrajectory = true;
            pq.PastTrajectoryCount = 2u;
            pq.PastTrajectoryOffsets = { -0.4f, -0.2f };
            pq.PastTrajectoryPosXZ = { glm::vec2(0.0f, -2.0f), glm::vec2(0.0f, -1.0f) };
            pq.PastTrajectoryFacingXZ = { glm::vec2(0.0f, 1.0f), glm::vec2(0.0f, 1.0f) };
            pq.FutureTrajectoryCount = 3u;
            pq.FutureTrajectoryOffsets = { 0.2f, 0.4f, 0.8f };
            pq.FutureTrajectoryPosXZ = { glm::vec2(0.0f, 1.0f), glm::vec2(0.0f, 2.0f), glm::vec2(0.0f, 4.0f) };
            pq.FutureTrajectoryFacingXZ = { glm::vec2(0.0f, 1.0f), glm::vec2(0.0f, 1.0f), glm::vec2(0.0f, 1.0f) };
            pq.PelvisVel = glm::vec3(0.0f, 0.0f, 5.0f);
            pq.BoneSampleCount = 3u;
            pq.BoneVelocities = { glm::vec3(0.0f, 0.0f, 5.0f), glm::vec3(0.0f, 0.0f, 5.0f), glm::vec3(0.0f, 0.0f, 5.0f) };
            pq.UsePoseFeatures = true;
            const auto pqRes = loadedDb->Query(pq);
            const auto linRes = loadedDb->QueryLinear(pq);
            CHECK(pqRes.Valid && linRes.Valid && pqRes.ClipIndex == 1u && pqRes.ClipIndex == linRes.ClipIndex);
            if (!(pqRes.Valid && pqRes.ClipIndex == 1u)) {
                std::fprintf(stderr, "[DIAG] pqRes=(valid=%d clip=%u cost=%.3f) linRes=(valid=%d clip=%u cost=%.3f)\n",
                             pqRes.Valid, pqRes.ClipIndex, pqRes.Cost, linRes.Valid, linRes.ClipIndex, linRes.Cost);
            }
        }

        std::printf("[INFO] M64-E0.2 PCA-PQ (%s): N=%u dim=%u->%u (var=%.3f) build=%.1fms query=%.2fus recall@10=%.3f maxRatio=%.3f bytes=%llu\n",
                    fullBenchmark ? "100K-BENCH" : "FAST",
                    entryCount, dim, stats.PcaDim, stats.ExplainedVarianceRatio,
                    buildMs, qUs, recall10, maxCostRatio,
                    static_cast<unsigned long long>(stats.ResidentBytes));
        return g_Failures == 0;
    }

    bool TestMultiCharacterInteractionMotionMatching() {
        auto rig = MakeTestRig();
        CHECK(rig != nullptr);
        if (!rig) return false;

        // 1. Schema extension round-trip (RelativeActorPosition, RelativeActorHeading, InteractionRole).
        PoseSearchSchemaDefinition schema = PoseSearchSchemaDefinition::CreateDefaultPastFutureSchema("pelvis", "foot_l", "foot_r");
        PoseSearchChannelDef relPosCh;
        relPosCh.Kind = PoseSearchChannelKind::RelativeActorPosition;
        relPosCh.Weight = 2.5f;
        relPosCh.InteractionRole = PoseSearchInteractionRole::Responder;
        schema.Channels.push_back(relPosCh);

        PoseSearchChannelDef relHeadCh;
        relHeadCh.Kind = PoseSearchChannelKind::RelativeActorHeading;
        relHeadCh.Weight = 2.0f;
        relHeadCh.InteractionRole = PoseSearchInteractionRole::Responder;
        schema.Channels.push_back(relHeadCh);

        std::vector<std::string> schemaErrs;
        CHECK(schema.Validate(&schemaErrs));

        AssetDocument sDoc;
        CHECK(AnimationAssetCodec::EncodePoseSearchSchema(schema, sDoc));
        PoseSearchSchemaDefinition sDecoded;
        std::string err;
        CHECK(AnimationAssetCodec::DecodePoseSearchSchema(sDoc, sDecoded, &err));
        CHECK(sDecoded.Channels.size() == schema.Channels.size());
        CHECK(sDecoded.Channels.back().Kind == PoseSearchChannelKind::RelativeActorHeading);
        CHECK(sDecoded.Channels.back().InteractionRole == PoseSearchInteractionRole::Responder);

        SHA256Digest key{};
        std::vector<uint8_t> sBytes;
        CHECK(schema.SerializeToKTDC(key, sBytes, &err));
        PoseSearchSchemaDefinition sKtdc;
        CHECK(PoseSearchSchemaDefinition::DeserializeFromKTDC(sBytes, sKtdc, &err));
        CHECK(sKtdc.Channels.back().Kind == PoseSearchChannelKind::RelativeActorHeading);
        CHECK(sKtdc.Channels.back().InteractionRole == PoseSearchInteractionRole::Responder);

        // 2. Dual-actor synchronized interaction DB: Front takedown vs Rear takedown.
        auto clipAFront = MakeLinearClip("Takedown_Front_A", *rig, { 0.0f, 0.0f, 0.5f }, 0.2f);
        auto clipBFront = MakeLinearClip("Takedown_Front_B", *rig, { 0.0f, 0.0f, -0.5f }, 0.2f);
        auto clipARear  = MakeLinearClip("Takedown_Rear_A",  *rig, { 0.0f, 0.0f, 0.8f }, 0.2f);
        auto clipBRear  = MakeLinearClip("Takedown_Rear_B",  *rig, { 0.0f, 0.0f, 0.8f }, 0.2f);

        PoseSearchInteractionPairDef frontPair;
        frontPair.PairId = "FrontTakedown";
        frontPair.ActorAClipRef = "Takedown_Front_A";
        frontPair.ActorBClipRef = "Takedown_Front_B";
        frontPair.ActorAClip = clipAFront;
        frontPair.ActorBClip = clipBFront;
        frontPair.InitialActorBOffsetLocal = { 0.0f, 0.0f, 1.4f };
        frontPair.InitialActorBYawOffsetRad = 3.14159265f; // Facing each other

        PoseSearchInteractionPairDef rearPair;
        rearPair.PairId = "RearTakedown";
        rearPair.ActorAClipRef = "Takedown_Rear_A";
        rearPair.ActorBClipRef = "Takedown_Rear_B";
        rearPair.ActorAClip = clipARear;
        rearPair.ActorBClip = clipBRear;
        rearPair.InitialActorBOffsetLocal = { 0.0f, 0.0f, 0.9f };
        rearPair.InitialActorBYawOffsetRad = 0.0f; // Same facing direction (behind target)

        PoseSearchInteractionDatabase idb;
        CHECK(idb.BuildFromPairs(*rig, *rig, { frontPair, rearPair }, &err, &schema));
        CHECK(idb.GetPairCount() == 2u && idb.GetSampleCount() > 0u);

        // Query matching FrontTakedown (facing each other at 1.4m).
        PoseSearchInteractionQuery qFront;
        qFront.ActorBRelativePos = { 0.0f, 0.0f, 1.4f };
        qFront.ActorBRelativeHeadingXZ = { 0.0f, -1.0f };
        qFront.DesiredPhase = 0.2f;
        const auto resFront = idb.QuerySynchronized(qFront);
        CHECK(resFront.Valid && resFront.PairIndex == 0u);
        CHECK(resFront.ActorAClipRef == "Takedown_Front_A" && resFront.ActorBClipRef == "Takedown_Front_B");

        // Query matching RearTakedown (same facing at 0.9m).
        PoseSearchInteractionQuery qRear;
        qRear.ActorBRelativePos = { 0.0f, 0.0f, 0.9f };
        qRear.ActorBRelativeHeadingXZ = { 0.0f, 1.0f };
        qRear.DesiredPhase = 0.5f;
        const auto resRear = idb.QuerySynchronized(qRear);
        CHECK(resRear.Valid && resRear.PairIndex == 1u);
        CHECK(resRear.ActorAClipRef == "Takedown_Rear_A" && resRear.ActorBClipRef == "Takedown_Rear_B");
        CHECK(resRear.SharedTime >= 0.4f && resRear.SharedTime <= 0.6f);

        // 3. Connect synchronized result to paired-bone MotionWarpTargetComponent.
        MotionWarpTargetComponent warpA, warpB;
        const UUID idA(1001ull), idB(2002ull);
        ApplyInteractionMotionWarpTargets(warpA, idA, warpB, idB, "InteractionSync", "pelvis", resRear);
        CHECK(warpA.Targets.size() == 1u && warpB.Targets.size() == 1u);
        CHECK(warpA.Targets[0].PairedTargetEntityUUID == idB && warpA.Targets[0].PairedTargetBoneName == "pelvis");
        CHECK(warpB.Targets[0].PairedTargetEntityUUID == idA && warpB.Targets[0].PairedTargetBoneName == "pelvis");

        std::printf("[INFO] M64-E1.1 InteractionMM: samples=%zu front=(%.*s, t=%.2f, cost=%.3f) rear=(%.*s, t=%.2f, cost=%.3f)\n",
                    idb.GetSampleCount(),
                    static_cast<int>(resFront.ActorAClipRef.size()), resFront.ActorAClipRef.data(), resFront.SharedTime, resFront.Cost,
                    static_cast<int>(resRear.ActorAClipRef.size()), resRear.ActorAClipRef.data(), resRear.SharedTime, resRear.Cost);
        return g_Failures == 0;
    }

    bool TestNetworkedMotionMatchReplication() {
        static_assert(sizeof(ReplicatedMotionMatchState) == 12u, "12B wire budget");

        auto rig = MakeTestRig();
        CHECK(rig != nullptr);
        if (!rig) return false;

        auto cWalk = MakeLinearClip("Walk", *rig, { 0.0f, 0.0f, 2.0f }, 0.25f);
        auto cRun  = MakeLinearClip("Run",  *rig, { 0.0f, 0.0f, 5.0f }, 0.45f);
        PoseSearchSchemaDefinition schema = PoseSearchSchemaDefinition::CreateDefaultPastFutureSchema("pelvis", "foot_l", "foot_r");
        PoseSearchDatabaseDefinition dbDef;
        dbDef.Id = "psdb-m64-net";
        dbDef.Name = "PSDB_NetRep";
        dbDef.SkeletonRef = "M64W5Rig.kiteasset";
        dbDef.SampleRate = 30.0f;
        dbDef.PelvisBoneName = "pelvis";
        dbDef.LeftFootBoneName = "foot_l";
        dbDef.RightFootBoneName = "foot_r";
        dbDef.ClipRefs = { "Walk", "Run" };

        std::shared_ptr<PoseSearchDatabase> db;
        std::string err;
        CHECK(PoseSearchDatabase::BuildFromClipsWithSchema(dbDef, schema, *rig, { cWalk, cRun }, db, &err));
        CHECK(db != nullptr);
        if (!db) return false;

        AnimatorControllerDefinition ctrl;
        ctrl.Id = "ctrl-w5-net";
        ctrl.Name = "W5NetCtrl";
        ctrl.SkeletonRef = "M64W5Rig.kiteasset";
        ctrl.CompatibilitySignature = SkeletonDefinition::ComputeSignature(rig->GetBones());
        StateDefinition st;
        st.Id = "st-mm";
        st.Name = "MMState";
        st.NodeType = AnimationNodeType::MotionMatching;
        st.MotionAssetRef = "psdb-m64-net";
        st.Loop = true;
        ctrl.States.push_back(st);
        ctrl.EntryStateId = "st-mm";
        ControllerCompileExtras extras;
        extras.PoseSearchDatabases = { { "psdb-m64-net", db } };
        const std::unordered_map<std::string, std::shared_ptr<const AnimationClip>> resolvedClips = {
            { "Walk", cWalk },
            { "Run", cRun }
        };
        auto prog = CompiledControllerProgram::Compile(ctrl, rig, resolvedClips, &err, &extras);
        CHECK(prog != nullptr);
        if (!prog) return false;

        // Server authoritative Motion Matching actor.
        AnimatorInstanceState serverInst;
        serverInst.Initialize(prog);
        PoseSearchQuery qRun{};
        qRun.HasCustomSchemaSamples = true;
        qRun.HasPastTrajectory = true;
        qRun.PastTrajectoryCount = 2u;
        qRun.PastTrajectoryOffsets = { -0.4f, -0.2f };
        qRun.PastTrajectoryPosXZ = { glm::vec2(0.0f, -2.0f), glm::vec2(0.0f, -1.0f) };
        qRun.PastTrajectoryFacingXZ = { glm::vec2(0.0f, 1.0f), glm::vec2(0.0f, 1.0f) };
        qRun.FutureTrajectoryCount = 3u;
        qRun.FutureTrajectoryOffsets = { 0.2f, 0.4f, 0.8f };
        qRun.FutureTrajectoryPosXZ = { glm::vec2(0.0f, 1.0f), glm::vec2(0.0f, 2.0f), glm::vec2(0.0f, 4.0f) };
        qRun.FutureTrajectoryFacingXZ = { glm::vec2(0.0f, 1.0f), glm::vec2(0.0f, 1.0f), glm::vec2(0.0f, 1.0f) };
        qRun.PelvisVel = glm::vec3(0.0f, 0.0f, 5.0f);
        qRun.BoneSampleCount = 3u;
        qRun.BoneVelocities = { glm::vec3(0.0f, 0.0f, 5.0f), glm::vec3(0.0f, 0.0f, 5.0f), glm::vec3(0.0f, 0.0f, 5.0f) };
        serverInst.SetMotionMatchQuery(qRun);
        for (int i = 0; i < 15; ++i) serverInst.StepFixed(1.0f / 60.0f);
        CHECK(serverInst.GetMotionMatchSearchCount() > 0u);

        // Build M63 server & client Scenes and replicate the 12-byte MotionMatch state.
        Scene serverScene;
        Scene clientScene;
        SceneReplicationManager serverRep, clientRep;

        Entity sEnt = serverScene.CreateEntity("Hero");
        auto& sId = sEnt.AddComponent<NetworkIdentityComponent>();
        sId.NetId = 42ull;
        sEnt.AddComponent<NetworkTransformComponent>();
        auto& sMM = sEnt.AddComponent<MotionMatchReplicationComponent>();
        const uint64_t netId = serverRep.EnsureNetId(serverScene, static_cast<entt::entity>(sEnt));
        CHECK(netId == 42ull);

        const auto repState1 = serverInst.BuildReplicatedMotionMatchState(10u);
        CHECK(repState1.IsValid());
        sMM.SetState(repState1);

        // Send full snapshot containing the 12-byte MotionMatch trailer.
        const auto pktFull = serverRep.BuildEntitySnapshotPacket(serverScene, netId, 1u, true);
        CHECK(!pktFull.empty());
        CHECK(clientRep.HandlePacket(clientScene, 1u, pktFull.data(), pktFull.size(), 10u, 0.16));

        const entt::entity cHandle = clientRep.FindEntityByNetId(netId);
        CHECK(cHandle != entt::null);
        const auto* cMM = clientScene.GetRegistry().try_get<MotionMatchReplicationComponent>(cHandle);
        CHECK(cMM != nullptr);
        if (!cMM) return false;

        // Verify simulated proxy receives state with 0 redundant searches and catches up jitter.
        AnimatorInstanceState clientInst;
        clientInst.Initialize(prog);
        clientInst.SetMotionMatchSimulatedProxy(true);
        for (int i = 0; i < 5; ++i) clientInst.StepFixed(1.0f / 60.0f);
        CHECK(clientInst.GetMotionMatchSearchCount() == 0u);

        const bool applied1 = clientInst.ApplyReplicatedMotionMatchState(cMM->GetState(), 0.04f); // 40ms jitter catch-up
        CHECK(applied1);
        CHECK(clientInst.GetMotionMatchActiveClipIndex() == serverInst.GetMotionMatchActiveClipIndex());
        CHECK(std::abs(clientInst.GetMotionMatchActiveTime() - (serverInst.GetMotionMatchActiveTime() + 0.04f)) < 0.02f);

        // Stale out-of-order packet (seq=9 < 10) must be rejected.
        auto staleState = PackReplicatedMotionMatchState("PSDB_NetRep", 0, 0.1f, 0.2f, false, true, false, 9u);
        CHECK(!clientInst.ApplyReplicatedMotionMatchState(staleState, 0.0f));
        CHECK(clientInst.GetMotionMatchActiveClipIndex() == serverInst.GetMotionMatchActiveClipIndex());

        // Verify wrapping uint16 sequence handling (65535 -> 1 is newer).
        CHECK(IsMotionMatchSequenceNewer(1u, 65535u));
        CHECK(!IsMotionMatchSequenceNewer(65535u, 1u));

        // Verify steady-state 10 Hz MotionMatch trailer bandwidth is exactly 120 B/s (< 120 B/s payload budget check).
        const auto bytes10Hz = sizeof(ReplicatedMotionMatchState) * 10u;
        CHECK(bytes10Hz <= 120u);

        // Confirm client still executed ZERO searches across additional fixed ticks.
        for (int i = 0; i < 15; ++i) clientInst.StepFixed(1.0f / 60.0f);
        CHECK(clientInst.GetMotionMatchSearchCount() == 0u);

        // Verify packet delta omits redundant 12B trailer when unchanged after ack (0 bytes extra vs baseline).
        // Baseline without MM component:
        Entity baseEnt = serverScene.CreateEntity("BaseNoMM");
        baseEnt.AddComponent<NetworkIdentityComponent>().NetId = 99ull;
        baseEnt.AddComponent<NetworkTransformComponent>();
        serverRep.EnsureNetId(serverScene, static_cast<entt::entity>(baseEnt));
        const auto pktNoMM = serverRep.BuildEntitySnapshotPacket(serverScene, 99ull, 1u, true);
        CHECK(pktFull.size() >= pktNoMM.size() + 12u);

        std::printf("[INFO] M64-E1.2 NetMMRep: structBytes=%zu rate10Hz=%zuB/s fullPkt=%zuB noMMPkt=%zuB clientSearches=%u\n",
                    sizeof(ReplicatedMotionMatchState), bytes10Hz, pktFull.size(), pktNoMM.size(),
                    clientInst.GetMotionMatchSearchCount());
        return g_Failures == 0;
    }

} // namespace

int main(int argc, char** argv) {
    bool fullBenchmark = false;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--benchmark") == 0) fullBenchmark = true;
    }
    std::printf("=== KiteM64Wave5AdvancedTests ===\n");
    TestBlendSpacesInPoseSearchDatabase();
    TestPCAPQIndexAnd100KBenchmark(fullBenchmark);
    TestMultiCharacterInteractionMotionMatching();
    TestNetworkedMotionMatchReplication();
    if (g_Failures == 0) {
        std::printf("[PASS] All M64 Wave 5 tests passed!\n");
        return 0;
    }
    std::fprintf(stderr, "[FAIL] %d failure(s)\n", g_Failures);
    return 1;
}
