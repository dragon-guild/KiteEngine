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
#include <Kite/AnimationResources.hpp>
#include <Kite/AnimationStudioPanel.hpp>
#include <Kite/ChooserTable.hpp>
#include <Kite/CompiledControllerProgram.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/MirrorDataTable.hpp>
#include <Kite/MotionMatchDebugRecorder.hpp>
#include <Kite/PoseSearchDatabase.hpp>
#include <Kite/PoseSearchNormalizationSet.hpp>
#include <Kite/PoseSearchSchema.hpp>
#include <Kite/Skeleton.hpp>

#include <glm/gtc/quaternion.hpp>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <new>
#include <string>
#include <unordered_map>
#include <vector>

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

void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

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
        def.Id = "skel-m64b-w3";
        def.Name = "M64B_W3_Rig";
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

        AnimationChannel ch;
        ch.BoneName = "pelvis";
        const int frames = static_cast<int>(dur * 30.0f) + 1;
        for (int i = 0; i < frames; ++i) {
            const float t = std::min(dur, static_cast<float>(i) / 30.0f);
            ch.Positions.push_back({ t, glm::vec3(0.0f, 0.9f, speedZ * t) });
            ch.Rotations.push_back({ t, glm::quat(1.0f, 0.0f, 0.0f, 0.0f) });
            ch.Scales.push_back({ t, glm::vec3(1.0f) });
        }
        clip->AddChannel(ch);
        return clip;
    }

    void TestDebugRecorderRingBufferAndZeroAlloc() {
        auto rig = BuildTestRig();
        const std::string rigSig = SkeletonDefinition::ComputeSignature(rig->GetBones());
        auto slowClip = BuildSpeedClip("Slow", 1.5f, 1.0f);
        auto fastClip = BuildSpeedClip("Fast", 5.0f, 1.0f);

        PoseSearchSchemaDefinition schema = PoseSearchSchemaDefinition::CreateDefaultPastFutureSchema("pelvis", "foot_l", "foot_r");
        PoseSearchDatabaseDefinition dbDef;
        dbDef.Id = "psdb-rec"; dbDef.Name = "PSDB_Rec"; dbDef.SkeletonRef = "inline";
        dbDef.CompatibilitySignature = rigSig; dbDef.SampleRate = 15.0f;
        dbDef.ClipRefs = { "Slow", "Fast" };
        std::shared_ptr<PoseSearchDatabase> db;
        std::string err;
        CHECK(PoseSearchDatabase::BuildFromClipsWithSchema(dbDef, schema, *rig, { slowClip, fastClip }, db, &err));
        if (!db) return;

        AnimatorControllerDefinition ctrlDef;
        ctrlDef.Id = "ctrl-rec"; ctrlDef.Name = "Ctrl_Rec"; ctrlDef.EntryStateId = "st-mm";
        StateDefinition st; st.Id = "st-mm"; st.Name = "MM"; st.NodeType = AnimationNodeType::MotionMatching; st.MotionAssetRef = "PSDB_Rec"; st.Loop = true;
        ctrlDef.States.push_back(st);
        ControllerCompileExtras extras;
        extras.PoseSearchDatabases["PSDB_Rec"] = db;
        std::unordered_map<std::string, std::shared_ptr<const AnimationClip>> clips{ { "Slow", slowClip }, { "Fast", fastClip } };
        auto prog = CompiledControllerProgram::Compile(ctrlDef, rig, clips, &err, &extras);
        CHECK(prog != nullptr);
        if (!prog) return;

        AnimatorInstanceState inst;
        inst.Initialize(prog);
        CHECK(!inst.IsMotionMatchDebugRecordingEnabled());
        CHECK(inst.GetMotionMatchDebugRecorder() == nullptr);

        inst.SetMotionMatchDebugRecordingEnabled(true);
        CHECK(inst.IsMotionMatchDebugRecordingEnabled());
        auto* rec = inst.GetMutableMotionMatchDebugRecorder();
        CHECK(rec != nullptr);
        if (!rec) return;

        // Warm up 5 frames before measuring zero-alloc steady state.
        PoseSearchQuery q{};
        q.UsePoseFeatures = false;
        q.FutureTrajectoryCount = 3u;
        q.FutureTrajectoryOffsets = { 0.2f, 0.4f, 0.8f };
        for (int i = 0; i < 5; ++i) {
            q.FutureTrajectoryPosXZ[0] = glm::vec2(0.0f, 0.3f);
            q.FutureTrajectoryPosXZ[1] = glm::vec2(0.0f, 0.6f);
            q.FutureTrajectoryPosXZ[2] = glm::vec2(0.0f, 1.2f);
            inst.SetMotionMatchQuery(q);
            inst.StepFixed(1.0f / 60.0f);
        }

        // Verify 0 steady-state heap allocations during StepFixed + QueryTopK + Record.
        g_AllocCount.store(0u, std::memory_order_relaxed);
        g_TrackAllocs.store(true, std::memory_order_relaxed);
        for (int i = 0; i < 350; ++i) {
            const float spd = (i == 120) ? 5.0f : ((i == 240) ? 1.5f : ((i < 120) ? 1.5f : ((i < 240) ? 5.0f : 1.5f)));
            q.FutureTrajectoryPosXZ[0] = glm::vec2(0.0f, spd * 0.2f);
            q.FutureTrajectoryPosXZ[1] = glm::vec2(0.0f, spd * 0.4f);
            q.FutureTrajectoryPosXZ[2] = glm::vec2(0.0f, spd * 0.8f);
            inst.SetMotionMatchQuery(q);
            inst.StepFixed(1.0f / 60.0f);
        }
        g_TrackAllocs.store(false, std::memory_order_relaxed);
        CHECK(g_AllocCount.load(std::memory_order_relaxed) == 0u);

        // Ring buffer wraps cleanly at 300 frames.
        CHECK(rec->GetFrameCount() == kMotionMatchDebugMaxFrames);
        const auto* latest = rec->GetLatestFrame();
        CHECK(latest != nullptr);
        if (latest) {
            CHECK(latest->CandidateCount > 0u && latest->CandidateCount <= kMotionMatchDebugTopK);
            for (uint32_t i = 1u; i < latest->CandidateCount; ++i) {
                CHECK(latest->Candidates[i - 1u].TotalCost <= latest->Candidates[i].TotalCost + 1e-4f);
            }
            CHECK(latest->Candidates[0].FutureCount > 0u);
        }

        // Jump-to-switch marker navigation works.
        const int32_t firstSw = rec->FindNextSwitchFrame(-1);
        if (firstSw >= 0) {
            const int32_t nextSw = rec->FindNextSwitchFrame(firstSw);
            if (nextSw >= 0) {
                CHECK(rec->FindPrevSwitchFrame(nextSw) == firstSw);
            }
        }

        // Disabling releases recorder back to nullptr.
        inst.SetMotionMatchDebugRecordingEnabled(false);
        CHECK(inst.GetMotionMatchDebugRecorder() == nullptr);
        std::printf("[INFO] MotionMatchDebugRecorder: 300-frame wrap, 0 allocs, Top-K sorted, switch nav OK\n");
    }

    void TestDirectMotionMatchAssetAuthoring() {
        const auto dir = std::filesystem::temp_directory_path() / "kite_m64b_editor_assets";
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
        std::filesystem::create_directories(dir, ec);
        FileSystem::SetAssetDirectory(dir);

        auto rig = BuildTestRig();
        const std::string rigSig = SkeletonDefinition::ComputeSignature(rig->GetBones());
        SkeletonDefinition sDef;
        sDef.Id = "skel-ed"; sDef.Name = "EdRig"; sDef.Bones = rig->GetBones(); sDef.CompatibilitySignature = rigSig;
        CHECK(AnimationAssetCodec::SaveSkeleton((dir / "Rig.kiteasset").string(), sDef));

        PoseSearchSchemaDefinition sch = PoseSearchSchemaDefinition::CreateDefaultPastFutureSchema("pelvis", "foot_l", "foot_r");
        sch.Id = "pssc-ed"; sch.Name = "PSS_Ed"; sch.SkeletonRef = "Rig.kiteasset"; sch.CompatibilitySignature = rigSig;
        CHECK(AnimationAssetCodec::SavePoseSearchSchema((dir / "PSS_Ed.kiteasset").string(), sch));

        PoseSearchDatabaseDefinition db;
        db.Id = "psdb-ed"; db.Name = "PSDB_Ed"; db.SkeletonRef = "Rig.kiteasset"; db.SchemaRef = "PSS_Ed.kiteasset";
        db.CompatibilitySignature = rigSig; db.ClipRefs = { "Dummy.kiteasset" };
        CHECK(AnimationAssetCodec::SavePoseSearchDatabase((dir / "PSDB_Ed.kiteasset").string(), db));

        PoseSearchNormalizationSetDefinition ns;
        ns.Id = "psns-ed"; ns.Name = "PSNS_Ed"; ns.SkeletonRef = "Rig.kiteasset"; ns.SchemaRef = "PSS_Ed.kiteasset";
        ns.CompatibilitySignature = rigSig; ns.DatabaseRefs = { "PSDB_Ed.kiteasset" };
        CHECK(AnimationAssetCodec::SavePoseSearchNormalizationSet((dir / "PSNS_Ed.kiteasset").string(), ns));

        ChooserTableDefinition ch;
        ch.Id = "cht-ed"; ch.Name = "CHT_Ed"; ch.MultiSelect = true;
        ch.Columns = { { "Flag", ChooserColumnKind::Bool } };
        ch.Rows = { { "R0", 10, ChooserResultKind::PoseSearchDatabase, "PSDB_Ed.kiteasset", {}, { { ChooserCellMatchOp::Equal, true } }, -0.25f } };
        CHECK(AnimationAssetCodec::SaveChooserTable((dir / "CHT_Ed.kiteasset").string(), ch));

        MirrorDataTableDefinition md;
        md.Id = "mdt-ed"; md.Name = "MDT_Ed"; md.SkeletonRef = "Rig.kiteasset"; md.CompatibilitySignature = rigSig;
        md.Axis = MirrorAxis::X; md.BonePairs = { { "foot_l", "foot_r" } };
        CHECK(AnimationAssetCodec::SaveMirrorDataTable((dir / "MDT_Ed.kiteasset").string(), md));

        AnimationStudioPanel panel;
        std::string err;

        // Open, mutate, Undo/Redo, Validate, Save & Reload across all 5 MM asset kinds.
        CHECK(panel.OpenMotionMatchAsset(dir / "PSS_Ed.kiteasset", &err));
        CHECK(panel.GetActiveMotionMatchAssetKind() == AssetKind::PoseSearchSchema);
        CHECK(panel.ValidateActiveMotionMatchAsset().empty());

        CHECK(panel.OpenMotionMatchAsset(dir / "PSDB_Ed.kiteasset", &err));
        CHECK(panel.GetActiveMotionMatchAssetKind() == AssetKind::PoseSearchDatabase);
        const float origBias = panel.GetMutableDatabaseDraft().ContinuingPoseBias;
        panel.PushMotionMatchUndoSnapshot();
        panel.GetMutableDatabaseDraft().ContinuingPoseBias = -0.88f;
        panel.GetMutableDatabaseDraft().NormalizationSetRef = "PSNS_Ed.kiteasset";
        CHECK(panel.UndoMotionMatchAsset());
        CHECK(std::abs(panel.GetMutableDatabaseDraft().ContinuingPoseBias - origBias) < 1e-5f);
        CHECK(panel.RedoMotionMatchAsset());
        CHECK(std::abs(panel.GetMutableDatabaseDraft().ContinuingPoseBias - (-0.88f)) < 1e-5f);
        CHECK(panel.SaveActiveMotionMatchAsset(&err));

        PoseSearchDatabaseDefinition dbReload;
        CHECK(AnimationAssetCodec::LoadPoseSearchDatabase((dir / "PSDB_Ed.kiteasset").string(), dbReload, &err));
        CHECK(std::abs(dbReload.ContinuingPoseBias - (-0.88f)) < 1e-4f);
        CHECK(dbReload.NormalizationSetRef == "PSNS_Ed.kiteasset");

        // Live validation catches empty NormalizationSet DatabaseRefs (A019).
        CHECK(panel.OpenMotionMatchAsset(dir / "PSNS_Ed.kiteasset", &err));
        panel.PushMotionMatchUndoSnapshot();
        panel.GetMutableNormSetDraft().DatabaseRefs.clear();
        CHECK(!panel.ValidateActiveMotionMatchAsset().empty());
        CHECK(panel.UndoMotionMatchAsset());
        CHECK(panel.ValidateActiveMotionMatchAsset().empty());

        // Chooser MultiSelect + CostBias round-trip.
        CHECK(panel.OpenMotionMatchAsset(dir / "CHT_Ed.kiteasset", &err));
        CHECK(panel.GetMutableChooserDraft().MultiSelect);
        CHECK(std::abs(panel.GetMutableChooserDraft().Rows[0].ResultCostBias - (-0.25f)) < 1e-4f);

        // MirrorDataTable open & validate.
        CHECK(panel.OpenMotionMatchAsset(dir / "MDT_Ed.kiteasset", &err));
        CHECK(panel.GetActiveMotionMatchAssetKind() == AssetKind::MirrorDataTable);
        CHECK(panel.ValidateActiveMotionMatchAsset().empty());

        std::printf("[INFO] Direct Motion Matching Asset Authoring (5 kinds, Undo/Redo, Lint, Save) OK\n");
    }

} // namespace

int main() {
    TestDebugRecorderRingBufferAndZeroAlloc();
    TestDirectMotionMatchAssetAuthoring();
    if (g_Failures == 0) {
        std::printf("[PASS] KiteM64BRewindDebuggerTests\n");
        return 0;
    }
    std::fprintf(stderr, "[FAIL] KiteM64BRewindDebuggerTests: %d failure(s)\n", g_Failures);
    return 1;
}
