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
#include <Kite/CompiledControllerProgram.hpp>
#include <Kite/PoseSearchDatabase.hpp>
#include <Kite/PoseSearchSchema.hpp>

#include <glm/gtc/matrix_transform.hpp>

#include <cmath>
#include <cstdio>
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

} // namespace

int main(int argc, char** argv) {
    (void)argc; (void)argv;
    std::printf("=== KiteM64Wave5AdvancedTests ===\n");
    TestBlendSpacesInPoseSearchDatabase();
    if (g_Failures == 0) {
        std::printf("[PASS] All M64 Wave 5 tests passed!\n");
        return 0;
    }
    std::fprintf(stderr, "[FAIL] %d failure(s)\n", g_Failures);
    return 1;
}
