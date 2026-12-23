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
#include <Kite/AnimationComponents.hpp>
#include <Kite/AnimationDefinition.hpp>
#include <Kite/AnimationStateMachine.hpp>
#include <Kite/AssetLinter.hpp>
#include <Kite/CompiledControllerProgram.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/JobSystem.hpp>
#include <Kite/QuantizedAnimationClip.hpp>
#include <Kite/RigGraph.hpp>
#include <Kite/RigGraphSequence.hpp>
#include <Kite/Scene.hpp>
#include <Kite/Skeleton.hpp>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

using namespace Kite;

namespace {

    int g_Failures = 0;

    void Check(bool cond, const char* msg) {
        if (!cond) {
            std::cerr << "[FAIL] " << msg << "\n";
            ++g_Failures;
        }
    }

    Bone MakeBone(const char* name, int32_t parentId, const glm::vec3& localPos) {
        Bone b;
        b.Name = name;
        b.ParentID = parentId;
        b.LocalTransform = glm::translate(glm::mat4(1.0f), localPos);
        b.InverseBindMatrix = glm::mat4(1.0f);
        return b;
    }

    std::shared_ptr<Skeleton> BuildRig() {
        auto rig = std::make_shared<Skeleton>("M57BakeRig");
        const int root = rig->AddBone(MakeBone("Root", -1, { 0.0f, 0.0f, 0.0f }));
        const int pelvis = rig->AddBone(MakeBone("Pelvis", root, { 0.0f, 1.0f, 0.0f }));
        const int spine = rig->AddBone(MakeBone("Spine", pelvis, { 0.0f, 0.3f, 0.0f }));
        const int upper = rig->AddBone(MakeBone("UpperArmR", spine, { 0.2f, 0.2f, 0.0f }));
        const int forearm = rig->AddBone(MakeBone("ForearmR", upper, { 0.3f, 0.0f, 0.0f }));
        rig->AddBone(MakeBone("TwistR", forearm, { 0.15f, 0.0f, 0.0f }));
        rig->AddBone(MakeBone("HandR", forearm, { 0.28f, 0.0f, 0.0f }));
        const size_t n = rig->GetBoneCount();
        std::vector<glm::mat4> globals(n, glm::mat4(1.0f));
        for (size_t i = 0; i < n; ++i) {
            const auto* b = rig->GetBone(static_cast<int>(i));
            globals[i] = (b->ParentID >= 0) ? (globals[static_cast<size_t>(b->ParentID)] * b->LocalTransform) : b->LocalTransform;
            if (auto* mut = rig->GetBone(static_cast<int>(i))) {
                mut->InverseBindMatrix = glm::inverse(globals[i]);
            }
        }
        rig->RebuildDerivedData();
        return rig;
    }

    std::shared_ptr<RigGraphProgram> BuildControlRigProgram(const std::shared_ptr<Skeleton>& rig) {
        RigGraphDefinition def;
        def.Id = "rg_m57_bake";
        def.Name = "BakeControlRig";
        def.CompatibilitySignature = SkeletonDefinition::ComputeSignature(rig->GetBones());

        RigControlDefinition handCtrl;
        handCtrl.Name = "Ctrl_HandR";
        handCtrl.ParentSpace = RigSpaceType::RigModel;
        handCtrl.ValueType = RigControlValueType::Transform;
        def.Controls.push_back(handCtrl);

        // ForwardSolve: GetControl -> TwoBoneIK -> TwistDistribute -> CorrectivePoseDriver
        RigGraphNodeDefinition getC;
        getC.Id = "fwd_get_ctrl";
        getC.OpCode = RigGraphOpCode::GetControl;
        getC.ControlName = "Ctrl_HandR";
        def.Nodes.push_back(getC);

        RigGraphNodeDefinition ik;
        ik.Id = "fwd_ik";
        ik.OpCode = RigGraphOpCode::TwoBoneIK;
        ik.PrimaryBone = "UpperArmR";
        ik.SecondaryBone = "ForearmR";
        ik.EndBone = "HandR";
        ik.InputNodeIds.push_back("fwd_get_ctrl");
        def.Nodes.push_back(ik);

        RigGraphNodeDefinition twist;
        twist.Id = "fwd_twist";
        twist.OpCode = RigGraphOpCode::TwistDistribute;
        twist.PrimaryBone = "TwistR";
        twist.SecondaryBone = "HandR";
        twist.VecB = glm::vec3(1.0f, 0.0f, 0.0f);
        twist.ScalarB = 0.5f;
        def.Nodes.push_back(twist);

        RigGraphNodeDefinition drv;
        drv.Id = "fwd_drv";
        drv.OpCode = RigGraphOpCode::CorrectivePoseDriver;
        drv.PrimaryBone = "HandR";
        drv.TargetName = "HandFlex";
        drv.ConeAngleDegrees = 90.0f;
        def.Nodes.push_back(drv);

        // BackwardSolve: GetBoneModel(HandR) -> SetControl(Ctrl_HandR)
        RigGraphNodeDefinition bwGet;
        bwGet.Id = "bw_get_hand";
        bwGet.OpCode = RigGraphOpCode::GetBoneModel;
        bwGet.PrimaryBone = "HandR";
        def.BackwardNodes.push_back(bwGet);

        RigGraphNodeDefinition bwSet;
        bwSet.Id = "bw_set_ctrl";
        bwSet.OpCode = RigGraphOpCode::SetControl;
        bwSet.ControlName = "Ctrl_HandR";
        bwSet.InputNodeIds.push_back("bw_get_hand");
        def.BackwardNodes.push_back(bwSet);

        std::shared_ptr<RigGraphProgram> prog;
        std::string diag;
        Check(RigGraphProgram::Compile(def, *rig, prog, &diag), "Compile ControlRig for bake");
        return prog;
    }

    void TestRoundTripBackwardEditBakeQuantize() {
        auto rig = BuildRig();
        auto prog = BuildControlRigProgram(rig);
        if (!prog) return;

        // Build source clip with animated HandR.
        auto srcClip = std::make_shared<AnimationClip>("SourceWave", 1.0f, 30.0f);
        AnimationChannel ch;
        ch.BoneName = "UpperArmR";
        ch.BoneIndex = rig->FindBoneIndex("UpperArmR");
        ch.Positions.push_back({ 0.0f, glm::vec3(0.2f, 0.2f, 0.0f) });
        ch.Positions.push_back({ 1.0f, glm::vec3(0.2f, 0.2f, 0.0f) });
        ch.Rotations.push_back({ 0.0f, glm::quat(1.0f, 0.0f, 0.0f, 0.0f) });
        ch.Rotations.push_back({ 0.5f, glm::angleAxis(glm::radians(35.0f), glm::vec3(0.0f, 0.0f, 1.0f)) });
        ch.Rotations.push_back({ 1.0f, glm::quat(1.0f, 0.0f, 0.0f, 0.0f) });
        ch.Scales.push_back({ 0.0f, glm::vec3(1.0f) });
        ch.Scales.push_back({ 1.0f, glm::vec3(1.0f) });
        srcClip->AddChannel(ch);

        // 1. BackwardSolve: Clip -> RigGraphSequence
        RigGraphSequence seq;
        std::string err;
        Check(RigGraphBackwardSolver::SolveFromClip(*prog, *rig, *srcClip, 30.0f, seq, &err),
              "RigGraphBackwardSolver::SolveFromClip");
        Check(seq.Tracks.size() == 1u && seq.Tracks[0].ControlName == "Ctrl_HandR", "BackwardSolve created Ctrl_HandR track");
        Check(seq.Tracks[0].Positions.size() >= 30u, "BackwardSolve sampled full clip frames");

        // 2. Edit a Control keyframe at t=0.5s.
        RigControlValue edited;
        edited.Transform.Translation = glm::vec3(0.55f, 1.65f, 0.15f);
        edited.HasOverride = true;
        seq.InsertControlKey("Ctrl_HandR", 0.5f, edited);

        // 3. Bake unreduced and reduced clips.
        RigBakeOptions unreducedOpts;
        unreducedOpts.SampleRate = 30.0f;
        unreducedOpts.EnableKeyReduction = false;
        unreducedOpts.ClipName = "BakedUnreduced";
        AnimationClipDefinition bakedRaw;
        Check(RigGraphClipBaker::BakeToClip(*prog, *rig, seq, unreducedOpts, bakedRaw, &err), "Bake unreduced clip");

        RigBakeOptions reducedOpts = unreducedOpts;
        reducedOpts.EnableKeyReduction = true;
        reducedOpts.ClipName = "BakedReduced";
        AnimationClipDefinition bakedReduced;
        Check(RigGraphClipBaker::BakeToClip(*prog, *rig, seq, reducedOpts, bakedReduced, &err), "Bake reduced clip");
        Check(bakedRaw.Channels.size() == rig->GetBoneCount(), "Baked clip contains all bone channels");
        Check(!bakedReduced.Curves.empty() && bakedReduced.Curves[0].Name == "HandFlex", "Baked clip includes HandFlex curve");

        size_t rawKeys = 0, redKeys = 0;
        for (const auto& c : bakedRaw.Channels) rawKeys += c.Positions.size() + c.Rotations.size() + c.Scales.size();
        for (const auto& c : bakedReduced.Channels) redKeys += c.Positions.size() + c.Rotations.size() + c.Scales.size();
        Check(redKeys < rawKeys, "Key reduction decreased baked keyframe count");

        // 4. Quantize baked clip via KTDC ANIM compressor.
        auto runtimeBaked = std::make_shared<AnimationClip>(bakedReduced.Name, bakedReduced.Duration, bakedReduced.FrameRate);
        for (const auto& chDef : bakedReduced.Channels) {
            runtimeBaked->AddChannel(chDef);
        }
        QuantizedAnimationClip qClip;
        QuantizedClipCompressionStats stats;
        Check(QuantizedAnimationClip::CompressFromClip(*runtimeBaked, bakedReduced.CompatibilitySignature, qClip, &stats, &err),
              "QuantizedAnimationClip::CompressFromClip on baked clip");
    }

    void TestAssetLinterA009AndA010() {
        const std::filesystem::path scratch = std::filesystem::path("build") / "test_scratch" / "M57_Linter";
        std::filesystem::remove_all(scratch);
        const std::filesystem::path assetsDir = scratch / "assets";
        std::filesystem::create_directories(assetsDir);

        auto rig = BuildRig();
        const std::string rigSig = SkeletonDefinition::ComputeSignature(rig->GetBones());
        SkeletonDefinition skelDef;
        skelDef.Id = "skel_m57_lint";
        skelDef.Name = "M57LintRig";
        skelDef.CompatibilitySignature = rigSig;
        skelDef.Bones = rig->GetBones();
        Check(AnimationAssetCodec::SaveSkeleton((assetsDir / "Rig.kiteasset").string(), skelDef), "Save lint skeleton");

        // Save a controller referencing TestRig.kiteasset so CookGraph treats TestRig.kiteasset as reachable.
        AnimatorControllerDefinition ctrlDef;
        ctrlDef.Id = "ctrl_m57_lint";
        ctrlDef.Name = "LintCtrl";
        ctrlDef.SkeletonRef = "Rig.kiteasset";
        ctrlDef.CompatibilitySignature = rigSig;
        ctrlDef.States.push_back({ "st_idle", "Idle", AnimationNodeType::Clip, "Idle.kiteasset" });
        ctrlDef.EntryStateId = "st_idle";
        ctrlDef.PoseGraphNodes.push_back({ "n_rig", "Rig", "ExecuteRigGraph", "TestRig.kiteasset" });
        ctrlDef.PoseGraphNodes.push_back({ "n_out", "Out", "OutputPose", "" });
        ctrlDef.PoseGraphLinks.push_back({ "l1", "n_rig", "n_out", "Input" });
        Check(AnimationAssetCodec::SaveAnimatorController((assetsDir / "Ctrl.kiteasset").string(), ctrlDef), "Save lint ctrl");

        AnimationClipDefinition idleDef;
        idleDef.Id = "clip_m57_lint";
        idleDef.Name = "Idle";
        idleDef.Duration = 1.0f;
        idleDef.FrameRate = 30.0f;
        idleDef.SkeletonRef = "Rig.kiteasset";
        idleDef.CompatibilitySignature = rigSig;
        Check(AnimationAssetCodec::SaveAnimationClip((assetsDir / "Idle.kiteasset").string(), idleDef), "Save lint clip");

        const std::string sceneYaml =
            "Scene: Main\n"
            "Entities:\n"
            "  - Entity: 1\n"
            "    TagComponent:\n      Tag: Actor\n"
            "    TransformComponent:\n      Translation: [0, 0, 0]\n      Rotation: [1, 0, 0, 0]\n      Scale: [1, 1, 1]\n"
            "    AnimatorComponent:\n      ControllerPath: Ctrl.kiteasset\n";
        FileSystem::WriteTextFile((assetsDir / "Start.kitescene").string(), sceneYaml);

        const std::filesystem::path projPath = scratch / "Project.kiteproj";
        const std::string projYaml =
            "Project:\n"
            "  SchemaVersion: 2\n"
            "  Name: M57Lint\n"
            "  StartScene: Start.kitescene\n"
            "  AssetDirectory: assets\n";
        FileSystem::WriteTextFile(projPath.string(), projYaml);

        auto hasDiag = [](const AssetLintReport& rep, CookGraphDiagnosticSeverity sev, const char* code) {
            for (const auto& d : rep.Diagnostics) {
                if (d.Severity == sev && d.Code == code) return true;
            }
            return false;
        };

        // Negative A009: inverted limits & missing parent written directly to bypass Validate guard.
        const std::string badCtrlRig =
            "AnimationRigGraph {\n"
            "    version: 2\n"
            "    id: \"rg_a009\"\n"
            "    name: \"BadCtrlRig\"\n"
            "    skeletonRef: \"Rig.kiteasset\"\n"
            "    RigControl {\n"
            "        name: \"BrokenCtrl\"\n"
            "        parentSpace: 1\n"
            "        parentName: \"NoSuchBone\"\n"
            "        clampTrans: true\n"
            "        minTrans: [5.0, 0.0, 0.0]\n"
            "        maxTrans: [-5.0, 0.0, 0.0]\n"
            "    }\n"
            "}\n";
        FileSystem::WriteIdentifiedTextFile((assetsDir / "TestRig.kiteasset").string(), badCtrlRig);
        const AssetLintReport rep9 = AssetLinter::LintProject(projPath);
        Check(hasDiag(rep9, CookGraphDiagnosticSeverity::Error, "A009"), "Inverted limits / missing control parent emits Error A009");

        // Warning A010: Forward uses Ctrl_A while Backward uses Ctrl_B.
        RigGraphDefinition warnDef;
        warnDef.Id = "rg_a010";
        warnDef.Name = "MismatchRig";
        warnDef.SkeletonRef = "Rig.kiteasset";
        warnDef.CompatibilitySignature = rigSig;
        RigControlDefinition cA; cA.Name = "Ctrl_A"; warnDef.Controls.push_back(cA);
        RigControlDefinition cB; cB.Name = "Ctrl_B"; warnDef.Controls.push_back(cB);
        RigGraphNodeDefinition fwd; fwd.Id = "f0"; fwd.OpCode = RigGraphOpCode::GetControl; fwd.ControlName = "Ctrl_A"; warnDef.Nodes.push_back(fwd);
        RigGraphNodeDefinition bwd; bwd.Id = "b0"; bwd.OpCode = RigGraphOpCode::SetControl; bwd.ControlName = "Ctrl_B"; warnDef.BackwardNodes.push_back(bwd);
        Check(AnimationAssetCodec::SaveRigGraph((assetsDir / "TestRig.kiteasset").string(), warnDef), "Save A010 rig");
        const AssetLintReport rep10 = AssetLinter::LintProject(projPath);
        Check(hasDiag(rep10, CookGraphDiagnosticSeverity::Warning, "A010"), "Forward/Backward control mismatch emits Warning A010");

        std::filesystem::remove_all(scratch);
    }

    void TestCrowdBenchmark(int actorCount, int frameCount) {
        auto rig = BuildRig();
        auto rgProg = BuildControlRigProgram(rig);
        if (!rgProg) return;

        auto baseClip = std::make_shared<AnimationClip>("Idle", 1.0f, 30.0f);
        AnimatorControllerDefinition ctrlDef;
        ctrlDef.Id = "ctrl_m57_bench";
        ctrlDef.Name = "BenchCtrl";
        ctrlDef.States.push_back({ "st_idle", "Idle", AnimationNodeType::Clip, "base" });
        ctrlDef.EntryStateId = "st_idle";
        ctrlDef.PoseGraphNodes.push_back({ "n_rig", "ControlRig", "ExecuteRigGraph", "rg_m57_bake" });
        ctrlDef.PoseGraphNodes.push_back({ "n_out", "Output", "OutputPose", "" });
        ctrlDef.PoseGraphLinks.push_back({ "l1", "n_rig", "n_out", "Input" });
        ControllerCompileExtras extras;
        extras.RigGraphs["rg_m57_bake"] = rgProg;
        std::unordered_map<std::string, std::shared_ptr<const AnimationClip>> clips = { { "base", baseClip } };
        std::string err;
        auto prog = CompiledControllerProgram::Compile(ctrlDef, rig, clips, &err, &extras);
        Check(prog != nullptr, "Compile bench controller");
        if (!prog) return;

        const bool jobInitHere = !JobSystem::IsInitialized();
        if (jobInitHere) JobSystem::Init();
        {
            Scene scene;
            scene.OnRuntimeStart(nullptr);
            for (int i = 0; i < actorCount; ++i) {
                Entity e = scene.CreateEntity("RigCrowd_" + std::to_string(i));
                e.AddComponent<TransformComponent>();
                auto sm = std::make_shared<AnimationStateMachine>("CrowdSM");
                sm->BindCompiledProgram(prog);
                auto& ac = e.AddComponent<AnimatorComponent>();
                ac.Playing = true;
                ac.AnimatorInstance = std::make_shared<Animator>(rig);
                ac.AnimatorInstance->SetStateMachine(std::move(sm));
                ac.RigControlOverrides.InitializeFromProgram(*rgProg);
                BoneTransform target;
                target.Translation = glm::vec3(0.45f, 1.4f, 0.2f);
                ac.RigControlOverrides.SetTransform(*rgProg, "Ctrl_HandR", target, true);
            }

            // Warmup frame
            scene.ExecuteAnimationVFXPhase(Timestep(1.0f / 60.0f), nullptr);

            const auto t0 = std::chrono::high_resolution_clock::now();
            for (int f = 0; f < frameCount; ++f) {
                scene.ExecuteAnimationVFXPhase(Timestep(1.0f / 60.0f), nullptr);
            }
            const auto t1 = std::chrono::high_resolution_clock::now();
            const double msPerFrame = std::chrono::duration<double, std::milli>(t1 - t0).count() / static_cast<double>(std::max(1, frameCount));
            std::cout << "[M57 Benchmark] Active ControlRig v2 (" << actorCount << " actors x " << frameCount
                      << " frames): " << msPerFrame << " ms/frame\n";
#ifdef NDEBUG
            if (actorCount >= 500) {
                Check(msPerFrame < 2.0, "Release 500-actor ControlRig v2 budget < 2.0 ms/frame");
            }
#endif
            scene.OnRuntimeStop(nullptr);
        }
        if (jobInitHere) JobSystem::Shutdown();
    }

} // namespace

int main(int argc, char** argv) {
    int actors = 60;
    int frames = 10;
    for (int i = 1; i + 1 < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--actors") actors = std::max(1, std::atoi(argv[++i]));
        else if (arg == "--frames") frames = std::max(1, std::atoi(argv[++i]));
    }

    TestRoundTripBackwardEditBakeQuantize();
    TestAssetLinterA009AndA010();
    TestCrowdBenchmark(actors, frames);

    if (g_Failures != 0) {
        std::cerr << "KiteM57ControlRigBakingAndLinterTests FAILED (" << g_Failures << " failures)\n";
        return 1;
    }
    std::cout << "KiteM57ControlRigBakingAndLinterTests PASSED\n";
    return 0;
}
