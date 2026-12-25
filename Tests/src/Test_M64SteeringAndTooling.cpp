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
#include <Kite/AnimationDefinition.hpp>
#include <Kite/AnimationResources.hpp>
#include <Kite/AssetLinter.hpp>
#include <Kite/ChooserTable.hpp>
#include <Kite/MirrorDataTable.hpp>
#include <Kite/PoseSearchDatabase.hpp>
#include <Kite/PoseSearchSchema.hpp>
#include <Kite/SceneCharacterBridge.hpp>
#include <Kite/Skeleton.hpp>
#include <Kite/ViewportDebugDrawSettings.hpp>

#ifdef KITE_TEST_HAS_EDITOR_UI
#include <Kite/AnimationStudioPanel.hpp>
#endif

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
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
            const auto base = std::filesystem::temp_directory_path() / "KiteEngineM64CTests";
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
            MakeBone("foot_l", 1, glm::vec3(-0.12f, -0.90f, 0.0f)),
            MakeBone("foot_r", 1, glm::vec3(0.12f, -0.90f, 0.0f))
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
        def.Name = "M64CRig";
        def.Bones = std::move(bones);
        def.CompatibilitySignature = Kite::SkeletonDefinition::ComputeSignature(def.Bones);
        return def;
    }

    bool TestSteeringAndDebugFlags() {
        std::cout << "[M64-C1.2] Running TestSteeringAndDebugFlags...\n";
        bool ok = true;

        Kite::CharacterControllerComponent ccc;
        ok &= Check(!ccc.EnableRootMotionSteering, "Root Motion Steering defaults to false");
        ccc.EnableRootMotionSteering = true;
        ccc.RootMotionMaxSteerDegPerSec = 180.0f;
        ccc.RootMotionSteerWeight = 0.75f;
        ok &= Check(ccc.EnableRootMotionSteering && ccc.RootMotionMaxSteerDegPerSec == 180.0f,
                    "Root Motion Steering fields configurable");

        Kite::ViewportDebugDrawSettings dbg = Kite::ViewportDebugDrawSettings::Disabled();
        ok &= Check(!dbg.ShowMotionMatching && !dbg.HasAnyOverlayEnabled(),
                    "ViewportDebugDrawSettings::Disabled clears ShowMotionMatching");
        dbg.Enabled = true;
        dbg.ShowMotionMatching = true;
        ok &= Check(dbg.HasAnyOverlayEnabled(), "ShowMotionMatching activates HasAnyOverlayEnabled()");
        return ok;
    }

    bool TestAssetLinterA015ToA018(const std::string& cookerExe) {
        std::cout << "[M64-C1.2] Running TestAssetLinterA015ToA018...\n";
        bool ok = true;
        ScopedTempDir tmp("LintM64");
        const auto assetsDir = tmp.Root / "assets";
        std::filesystem::create_directories(assetsDir);

        const auto rigDef = MakeRigDef();
        std::string err;
        ok &= Check(Kite::AnimationAssetCodec::SaveSkeleton((assetsDir / "Rig.kiteasset").string(), rigDef, &err),
                    "Save Rig.kiteasset");

        // Valid assets.
        auto validSchema = Kite::PoseSearchSchemaDefinition::CreateDefaultPastFutureSchema("pelvis", "foot_l", "foot_r");
        validSchema.SkeletonRef = "Rig.kiteasset";
        validSchema.CompatibilitySignature = rigDef.CompatibilitySignature;
        ok &= Check(Kite::AnimationAssetCodec::SavePoseSearchSchema((assetsDir / "ValidSchema.kiteasset").string(), validSchema, &err),
                    "Save ValidSchema.kiteasset");

        auto rig = Kite::BuildAnimationSkeleton(rigDef);
        auto validMir = Kite::MirrorDataTable::AutoGeneratePairs(*rig, Kite::MirrorAxis::X, "ValidMirror");
        validMir.SkeletonRef = "Rig.kiteasset";
        ok &= Check(Kite::AnimationAssetCodec::SaveMirrorDataTable((assetsDir / "ValidMirror.kiteasset").string(), validMir, &err),
                    "Save ValidMirror.kiteasset");

        Kite::AnimationClipDefinition clipDef;
        clipDef.SchemaVersion = 1u; clipDef.Id = Kite::GenerateAnimationId();
        clipDef.Name = "Walk"; clipDef.Duration = 1.0f; clipDef.FrameRate = 30.0f;
        clipDef.SkeletonRef = "Rig.kiteasset";
        clipDef.CompatibilitySignature = rigDef.CompatibilitySignature;
        clipDef.PoseSearchWindows = {
            { "w-ok", Kite::PoseSearchWindowKind::ModifyCost, 0.1f, 0.5f, -0.2f, "Good" }
        };
        ok &= Check(Kite::AnimationAssetCodec::SaveAnimationClipInline((assetsDir / "Walk.kiteasset").string(), clipDef, &err),
                    "Save Walk.kiteasset");

        Kite::PoseSearchDatabaseDefinition validDb;
        validDb.Id = Kite::GenerateAnimationId(); validDb.Name = "ValidDB";
        validDb.SkeletonRef = "Rig.kiteasset"; validDb.SchemaRef = "ValidSchema.kiteasset";
        validDb.MirrorDataTableRef = "ValidMirror.kiteasset";
        validDb.CompatibilitySignature = rigDef.CompatibilitySignature;
        validDb.ClipRefs = { "Walk.kiteasset" };
        ok &= Check(Kite::AnimationAssetCodec::SavePoseSearchDatabase((assetsDir / "ValidDB.kiteasset").string(), validDb, &err),
                    "Save ValidDB.kiteasset");

        Kite::ChooserTableDefinition validChooser;
        validChooser.Id = Kite::GenerateAnimationId(); validChooser.Name = "ValidChooser";
        validChooser.Columns = {
            { "Grounded", Kite::ChooserColumnKind::Bool },
            { "Speed", Kite::ChooserColumnKind::FloatRange }
        };
        Kite::ChooserRowDefinition r1;
        r1.Name = "Run"; r1.Priority = 10;
        r1.ResultKind = Kite::ChooserResultKind::PoseSearchDatabase;
        r1.ResultAssetRef = "ValidDB.kiteasset";
        Kite::ChooserCellPredicate cTrue; cTrue.Op = Kite::ChooserCellMatchOp::Equal; cTrue.BoolValue = true;
        Kite::ChooserCellPredicate cSpd; cSpd.Op = Kite::ChooserCellMatchOp::InRange; cSpd.FloatMin = 1.0f; cSpd.FloatMax = 10.0f;
        r1.Cells = { cTrue, cSpd };
        validChooser.Rows = { r1 };
        validChooser.FallbackResultKind = Kite::ChooserResultKind::PoseSearchDatabase;
        validChooser.FallbackAssetRef = "ValidDB.kiteasset";
        ok &= Check(Kite::AnimationAssetCodec::SaveChooserTable((assetsDir / "ValidChooser.kiteasset").string(), validChooser, &err),
                    "Save ValidChooser.kiteasset");

        {
            std::ofstream ofs(assetsDir / "Start.kitescene");
            ofs << "Scene: Start\nEntities:\n";
        }
        const auto projPath = tmp.Root / "Project.kiteproj";
        {
            std::ofstream ofs(projPath);
            ofs << "Project:\n  SchemaVersion: 2\n  Name: M64Lint\n  StartScene: Start.kitescene\n  AssetDirectory: assets\n  RHIBackend: Direct3D12\n";
        }

        // Valid project must report 0 errors for A015-A018.
        Kite::AssetLintOptions opts{};
        opts.ValidateTextures = false;
        opts.ValidateNaniteGeometry = false;
        opts.ValidateLightingAndColorAssets = false;
        opts.ValidateM37ShaderPrewarm = false;
        const auto validRep = Kite::AssetLinter::LintProject(projPath, opts);
        size_t validMmErrors = 0;
        for (const auto& d : validRep.Diagnostics) {
            if (d.Severity == Kite::CookGraphDiagnosticSeverity::Error &&
                (d.Code == "A015" || d.Code == "A016" || d.Code == "A017" || d.Code == "A018")) {
                std::cerr << "Unexpected valid lint error [" << d.Code << "]: " << d.Message << "\n";
                ++validMmErrors;
            }
        }
        ok &= Check(validMmErrors == 0u, "Valid M64 project passes A015-A018 with 0 errors");

        // Headless CLI check (mm-inspect & chooser-inspect).
        if (!cookerExe.empty() && std::filesystem::exists(cookerExe)) {
            auto runCli = [&](const std::string& args, std::string& outText) -> int {
                std::string cmd = "\"" + cookerExe + "\" " + args;
#ifdef _WIN32
                std::string winCmd = "\"" + cmd + "\"";
                FILE* pipe = _popen(winCmd.c_str(), "r");
#else
                FILE* pipe = popen(cmd.c_str(), "r");
#endif
                if (!pipe) return -1;
                char buf[512];
                outText.clear();
                while (std::fgets(buf, sizeof(buf), pipe)) outText += buf;
#ifdef _WIN32
                return _pclose(pipe);
#else
                return pclose(pipe);
#endif
            };

            std::string mmOut, chOut;
            const int mmRc = runCli("mm-inspect \"" + (assetsDir / "ValidDB.kiteasset").string() + "\" --format json", mmOut);
            ok &= Check(mmRc == 0 && mmOut.find("\"kind\":\"PoseSearchDatabase\"") != std::string::npos,
                        ("KiteCooker mm-inspect returns valid JSON: " + mmOut).c_str());

            const int chRc = runCli("chooser-inspect \"" + (assetsDir / "ValidChooser.kiteasset").string() +
                                    "\" --eval Grounded=true,Speed=4.5 --format json", chOut);
            ok &= Check(chRc == 0 &&
                            chOut.find("\"evalMatched\":true") != std::string::npos &&
                            chOut.find("ValidDB.kiteasset") != std::string::npos,
                        ("KiteCooker chooser-inspect evaluates correctly: " + chOut).c_str());
        } else {
            std::cout << "[M64-C1.2] Skipping CLI subprocess check (KiteCooker path not supplied)\n";
        }

        // Now add broken assets to trigger A015, A016, A017 (cycle), A018.
        auto badSchema = validSchema;
        badSchema.Id = Kite::GenerateAnimationId();
        badSchema.Channels.push_back({ Kite::PoseSearchChannelKind::BonePosition, 0.0f, "nonexistent_bone", 1.0f, 0.0f });
        Kite::AnimationAssetCodec::SavePoseSearchSchema((assetsDir / "BadSchema.kiteasset").string(), badSchema, &err);

        auto badDb = validDb;
        badDb.Id = Kite::GenerateAnimationId();
        badDb.SchemaRef = "MissingSchema.kiteasset";
        Kite::AnimationAssetCodec::SavePoseSearchDatabase((assetsDir / "BadDB.kiteasset").string(), badDb, &err);

        Kite::ChooserTableDefinition cycA, cycB;
        cycA.Id = Kite::GenerateAnimationId(); cycA.Name = "CycA";
        cycA.Rows = { { "ToB", 1, Kite::ChooserResultKind::ChooserTable, "CycB.kiteasset", {}, {} } };
        cycB.Id = Kite::GenerateAnimationId(); cycB.Name = "CycB";
        cycB.Rows = { { "ToA", 1, Kite::ChooserResultKind::ChooserTable, "CycA.kiteasset", {}, {} } };
        Kite::AnimationAssetCodec::SaveChooserTable((assetsDir / "CycA.kiteasset").string(), cycA, &err);
        Kite::AnimationAssetCodec::SaveChooserTable((assetsDir / "CycB.kiteasset").string(), cycB, &err);

        Kite::MirrorDataTableDefinition badMir;
        badMir.Id = Kite::GenerateAnimationId(); badMir.Name = "BadMir";
        badMir.SkeletonRef = "Rig.kiteasset";
        badMir.BonePairs = { { "missing_l", "missing_r" } };
        Kite::AnimationAssetCodec::SaveMirrorDataTable((assetsDir / "BadMirror.kiteasset").string(), badMir, &err);

        const auto badRep = Kite::AssetLinter::LintProject(projPath, opts);
        bool sawA015 = false, sawA016 = false, sawA017Cycle = false, sawA018 = false;
        for (const auto& d : badRep.Diagnostics) {
            if (d.Code == "A015") sawA015 = true;
            if (d.Code == "A016") sawA016 = true;
            if (d.Code == "A017" && d.Message.find("Cyclic") != std::string::npos) sawA017Cycle = true;
            if (d.Code == "A018") sawA018 = true;
        }
        ok &= Check(sawA015, "AssetLinter emits A015 for unknown schema bone");
        ok &= Check(sawA016, "AssetLinter emits A016 for missing SchemaRef on DB");
        ok &= Check(sawA017Cycle, "AssetLinter emits A017 for cyclic nested ChooserTable");
        ok &= Check(sawA018, "AssetLinter emits A018 for unknown MirrorDataTable bone pair");
        return ok;
    }

    bool TestEditorUIModelHelpers() {
#ifdef KITE_TEST_HAS_EDITOR_UI
        std::cout << "[M64-C1.2] Running TestEditorUIModelHelpers...\n";
        bool ok = true;
        Kite::AnimationStudioPanel panel;
        panel.AddDefaultSchemaChannel(Kite::PoseSearchChannelKind::TrajectoryPosition, -0.4f, "");
        panel.AddDefaultChooserRow();
        ok &= Check(panel.GetSchemaDraft().Channels.size() == 1u, "AddDefaultSchemaChannel adds channel");
        ok &= Check(panel.GetChooserDraft().Rows.size() == 1u, "AddDefaultChooserRow adds row");
        return ok;
#else
        return true;
#endif
    }

    bool TestAnimBakeFootLockCli(const std::string& cookerExe) {
        if (cookerExe.empty() || !std::filesystem::exists(cookerExe)) {
            std::cout << "[M64-C1.2] Skipping TestAnimBakeFootLockCli (KiteCooker path not supplied)\n";
            return true;
        }
        std::cout << "[M64-C1.2] Running TestAnimBakeFootLockCli...\n";
        bool ok = true;
        ScopedTempDir tmp("FootLockBake");
        const auto assetsDir = tmp.Root / "assets";
        std::filesystem::create_directories(assetsDir);

        const auto rigDef = MakeRigDef();
        std::string err;
        ok &= Check(Kite::AnimationAssetCodec::SaveSkeleton((assetsDir / "Rig.kiteasset").string(), rigDef, &err),
                    "Save Rig.kiteasset for footlock bake test");

        // Build synthetic walking clip (duration = 1.0s, 30 fps, root moves +2.0 m/s along +Z).
        // [0.0..0.5s]: Left foot planted in world at z=0.5, y=0.05; Right foot swings & lifts.
        // [0.5..1.0s]: Right foot planted in world at z=1.5, y=0.05; Left foot swings & lifts.
        Kite::AnimationClipDefinition clipDef;
        clipDef.SchemaVersion = 1u;
        clipDef.Id = Kite::GenerateAnimationId();
        clipDef.Name = "SynthWalk";
        clipDef.Duration = 1.0f;
        clipDef.FrameRate = 30.0f;
        clipDef.SkeletonRef = "Rig.kiteasset";
        clipDef.CompatibilitySignature = rigDef.CompatibilitySignature;

        Kite::AnimationFloatCurve keepCurve;
        keepCurve.Id = "curve-keep";
        keepCurve.Name = "KeepMe";
        keepCurve.Interpolation = Kite::AnimationInterpolation::Linear;
        keepCurve.Keys.push_back({ 0.0f, 0.25f });
        keepCurve.Keys.push_back({ 1.0f, 0.75f });
        clipDef.Curves.push_back(std::move(keepCurve));

        Kite::AnimationChannel chRoot, chL, chR;
        chRoot.BoneName = "root"; chRoot.BoneIndex = 0;
        chL.BoneName = "foot_l"; chL.BoneIndex = 2;
        chR.BoneName = "foot_r"; chR.BoneIndex = 3;

        for (int i = 0; i <= 30; ++i) {
            const float t = static_cast<float>(i) / 30.0f;
            const float rootZ = 2.0f * t;
            chRoot.Positions.push_back({ t, glm::vec3(0.0f, 0.0f, rootZ) });
            chRoot.Rotations.push_back({ t, glm::quat(1.0f, 0.0f, 0.0f, 0.0f) });

            glm::vec3 worldL(-0.12f, 0.05f, 0.5f);
            glm::vec3 worldR(0.12f, 0.05f, 1.5f);
            if (t > 0.5f) {
                const float u = (t - 0.5f) / 0.5f;
                worldL.z = 0.5f + 2.0f * u;
                worldL.y = 0.05f + 0.22f * std::sin(u * 3.14159265f);
            } else {
                const float u = t / 0.5f;
                worldR.z = -0.5f + 2.0f * u;
                worldR.y = 0.05f + 0.22f * std::sin(u * 3.14159265f);
            }
            // Convert world positions into pelvis-local (pelvis is at y=0.95 above root).
            chL.Positions.push_back({ t, glm::vec3(worldL.x, worldL.y - 0.95f, worldL.z - rootZ) });
            chR.Positions.push_back({ t, glm::vec3(worldR.x, worldR.y - 0.95f, worldR.z - rootZ) });
        }
        clipDef.Channels = { chRoot, chL, chR };

        const auto clipPath = assetsDir / "SynthWalk.kiteasset";
        ok &= Check(Kite::AnimationAssetCodec::SaveAnimationClipWithSidecar(clipPath.string(), clipDef, &err),
                    "Save SynthWalk.kiteasset with .animbin sidecar");
        const auto binPath = assetsDir / "SynthWalk.animbin";
        const auto binSizeBefore = std::filesystem::file_size(binPath);
        const auto binMtimeBefore = std::filesystem::last_write_time(binPath);

        std::string cmd = "\"" + cookerExe + "\" anim-bake-footlock \"" + clipPath.string() +
                          "\" --skeleton \"" + (assetsDir / "Rig.kiteasset").string() + "\" --format json";
#ifdef _WIN32
        cmd = "\"" + cmd + "\"";
        FILE* pipe = _popen(cmd.c_str(), "r");
#else
        FILE* pipe = popen(cmd.c_str(), "r");
#endif
        ok &= Check(pipe != nullptr, "Launch KiteCooker anim-bake-footlock");
        std::string outText;
        if (pipe) {
            char buf[512];
            while (std::fgets(buf, sizeof(buf), pipe)) outText += buf;
#ifdef _WIN32
            const int rc = _pclose(pipe);
#else
            const int rc = pclose(pipe);
#endif
            ok &= Check(rc == 0, ("KiteCooker anim-bake-footlock exit 0: " + outText).c_str());
        }

        // Verify .animbin sidecar was untouched.
        ok &= Check(std::filesystem::file_size(binPath) == binSizeBefore, ".animbin size unchanged");
        ok &= Check(std::filesystem::last_write_time(binPath) == binMtimeBefore, ".animbin mtime unchanged");

        Kite::AnimationClipDefinition reloaded;
        ok &= Check(Kite::AnimationAssetCodec::LoadAnimationClip(clipPath.string(), reloaded, &err),
                    ("Reload baked SynthWalk.kiteasset: " + err).c_str());
        ok &= Check(reloaded.Channels.size() == 3u, "Reloaded clip keeps all 3 bone channels");

        const Kite::AnimationFloatCurve* cL = nullptr;
        const Kite::AnimationFloatCurve* cR = nullptr;
        const Kite::AnimationFloatCurve* cKeep = nullptr;
        for (const auto& c : reloaded.Curves) {
            if (c.Name == "FootLock_L") cL = &c;
            if (c.Name == "FootLock_R") cR = &c;
            if (c.Name == "KeepMe") cKeep = &c;
        }
        ok &= Check(cKeep != nullptr && cKeep->Keys.size() == 2u, "Existing non-footlock curve preserved");
        ok &= Check(cL != nullptr && cR != nullptr, "FootLock_L and FootLock_R curves baked");
        if (cL && cR) {
            for (const auto& k : cL->Keys) {
                ok &= Check(k.Value >= 0.0f && k.Value <= 1.0f, "FootLock_L key in [0,1]");
            }
            for (const auto& k : cR->Keys) {
                ok &= Check(k.Value >= 0.0f && k.Value <= 1.0f, "FootLock_R key in [0,1]");
            }
            const float lStance = cL->Evaluate(0.25f);
            const float lSwing  = cL->Evaluate(0.75f);
            const float rSwing  = cR->Evaluate(0.25f);
            const float rStance = cR->Evaluate(0.75f);
            std::cout << "  Baked eval: L(0.25)=" << lStance << " L(0.75)=" << lSwing
                      << " R(0.25)=" << rSwing << " R(0.75)=" << rStance << "\n";
            ok &= Check(lStance > 0.9f && lSwing < 0.1f, "FootLock_L high in stance and low in swing");
            ok &= Check(rStance > 0.9f && rSwing < 0.1f, "FootLock_R high in stance and low in swing");
        }
        return ok;
    }

    bool TestPredictiveRootYawLookAheadAndSteering() {
        std::cout << "[M64-PredictiveSteering] Running TestPredictiveRootYawLookAheadAndSteering...\n";
        bool ok = true;

        Kite::SkeletonDefinition rigDef;
        rigDef.SchemaVersion = 1u;
        rigDef.Id = Kite::GenerateAnimationId();
        rigDef.Name = "YawRig";
        rigDef.Bones = {
            MakeBone("root", -1, glm::vec3(0.0f)),
            MakeBone("pelvis", 0, glm::vec3(0.0f, 0.95f, 0.0f))
        };
        {
            std::vector<glm::mat4> g(rigDef.Bones.size(), glm::mat4(1.0f));
            for (size_t i = 0; i < rigDef.Bones.size(); ++i) {
                const int p = rigDef.Bones[i].ParentID;
                g[i] = (p >= 0) ? (g[static_cast<size_t>(p)] * rigDef.Bones[i].LocalTransform) : rigDef.Bones[i].LocalTransform;
                rigDef.Bones[i].InverseBindMatrix = glm::inverse(g[i]);
            }
            rigDef.CompatibilitySignature = Kite::SkeletonDefinition::ComputeSignature(rigDef.Bones);
        }
        auto rig = Kite::BuildAnimationSkeleton(rigDef);

        // Clip rotating +90 deg (+pi/2) over 0.5s linearly.
        const float dur = 0.5f;
        const float halfPi = 1.57079633f;
        auto turnClip = std::make_shared<Kite::AnimationClip>("Turn90", dur, 30.0f);
        Kite::RootMotionConfig rm;
        rm.Mode = Kite::RootMotionMode::RootBone;
        rm.ExtractTranslationX = true;
        rm.ExtractTranslationZ = true;
        rm.ExtractYaw = true;
        turnClip->SetRootMotion(rm);
        Kite::AnimationChannel rootCh;
        rootCh.BoneName = "root"; rootCh.BoneIndex = 0;
        for (int i = 0; i <= 15; ++i) {
            const float t = dur * static_cast<float>(i) / 15.0f;
            const float yaw = halfPi * (t / dur);
            rootCh.Positions.push_back({ t, glm::vec3(0.0f) });
            rootCh.Rotations.push_back({ t, glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f)) });
        }
        std::vector<std::string> errs;
        turnClip->ReplaceChannels({ rootCh }, rig.get(), &errs);

        Kite::AnimatorControllerDefinition ctrlDef;
        ctrlDef.SchemaVersion = 1u;
        ctrlDef.Id = Kite::GenerateAnimationId();
        ctrlDef.Name = "YawCtrl";
        ctrlDef.CompatibilitySignature = rigDef.CompatibilitySignature;
        Kite::StateDefinition st;
        st.Id = "st-turn"; st.Name = "Turn";
        st.NodeType = Kite::AnimationNodeType::Clip;
        st.MotionAssetRef = "Turn90.kiteasset";
        st.Loop = false;
        ctrlDef.States.push_back(st);
        ctrlDef.EntryStateId = st.Id;

        std::string err;
        auto prog = Kite::CompiledControllerProgram::Compile(ctrlDef, rig, { { "Turn90.kiteasset", turnClip } }, &err);
        ok &= Check(prog != nullptr, ("Compile YawCtrl: " + err).c_str());
        if (!prog) return false;

        Kite::AnimatorInstanceState inst;
        inst.Initialize(prog);
        const float predYaw = inst.ComputePredictedRootMotionYaw(0.35f);
        const float expectedYaw = halfPi * (0.35f / dur); // ~1.0996 rad (~63 deg)
        std::cout << "  Predicted look-ahead yaw (0.35s): " << predYaw << " rad (expected ~" << expectedYaw << " rad)\n";
        ok &= Check(std::abs(predYaw - expectedYaw) < 0.05f,
                    "ComputePredictedRootMotionYaw matches clip yaw curve");

        // Verify residual yaw logic cancels steering when clip yaw already covers target heading.
        const float yawErr = 0.8f;
        const float residual = (predYaw * yawErr > 0.0f)
            ? ((yawErr > 0.0f) ? std::max(0.0f, yawErr - predYaw) : std::min(0.0f, yawErr - predYaw))
            : yawErr;
        ok &= Check(residual == 0.0f, "Predictive steering produces 0 residual when clip already turns far enough");
        return ok;
    }

} // namespace

int main(int argc, char** argv) {
    std::string cookerExe;
    for (int i = 1; i + 1 < argc; ++i) {
        if (std::string(argv[i]) == "--cooker-exe") {
            cookerExe = argv[i + 1];
        }
    }
    bool allOk = true;
    allOk &= TestSteeringAndDebugFlags();
    allOk &= TestAssetLinterA015ToA018(cookerExe);
    allOk &= TestAnimBakeFootLockCli(cookerExe);
    allOk &= TestPredictiveRootYawLookAheadAndSteering();
    allOk &= TestEditorUIModelHelpers();
    if (!allOk) {
        std::cerr << "KiteM64SteeringAndToolingTests: FAILED\n";
        return 1;
    }
    std::cout << "KiteM64SteeringAndToolingTests: ALL PASS\n";
    return 0;
}
