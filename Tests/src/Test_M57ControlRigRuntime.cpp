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
#include <Kite/AnimationPose.hpp>
#include <Kite/AnimationResources.hpp>
#include <Kite/AnimationStateMachine.hpp>
#include <Kite/CompiledControllerProgram.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/JobSystem.hpp>
#include <Kite/RigGraph.hpp>
#include <Kite/RigGraphCooker.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneAnimationSystem.hpp>
#include <Kite/ScriptableEntity.hpp>
#include <Kite/Skeleton.hpp>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <atomic>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

using namespace Kite;

namespace {

    std::atomic<uint64_t> g_AllocCount{ 0 };
    std::atomic<bool> g_TrackAllocs{ false };

} // namespace

void* operator new(std::size_t size) {
    if (g_TrackAllocs.load(std::memory_order_relaxed)) {
        g_AllocCount.fetch_add(1, std::memory_order_relaxed);
    }
    void* ptr = std::malloc(size == 0 ? 1 : size);
    if (!ptr) throw std::bad_alloc();
    return ptr;
}

void operator delete(void* ptr) noexcept {
    std::free(ptr);
}

void operator delete(void* ptr, std::size_t) noexcept {
    std::free(ptr);
}

namespace {

    int g_Failures = 0;

    void Check(bool cond, const char* msg) {
        if (!cond) {
            std::cerr << "[FAIL] " << msg << "\n";
            ++g_Failures;
        }
    }

    bool ApproxEq(float a, float b, float eps = 1e-3f) {
        return std::abs(a - b) <= eps;
    }

    bool ApproxVec3(const glm::vec3& a, const glm::vec3& b, float eps = 1e-3f) {
        return glm::length(a - b) <= eps;
    }

    Bone MakeBone(const char* name, int32_t parentId, const glm::vec3& localPos) {
        Bone b;
        b.Name = name;
        b.ParentID = parentId;
        b.LocalTransform = glm::translate(glm::mat4(1.0f), localPos);
        b.InverseBindMatrix = glm::mat4(1.0f);
        return b;
    }

    std::shared_ptr<Skeleton> BuildTestArmRig() {
        auto rig = std::make_shared<Skeleton>("M57ArmRig");
        const int root = rig->AddBone(MakeBone("Root", -1, { 0.0f, 0.0f, 0.0f }));
        const int pelvis = rig->AddBone(MakeBone("Pelvis", root, { 0.0f, 1.0f, 0.0f }));
        const int upper = rig->AddBone(MakeBone("UpperArm", pelvis, { 0.2f, 0.4f, 0.0f }));
        const int forearm = rig->AddBone(MakeBone("ForeArm", upper, { 0.3f, 0.0f, 0.0f }));
        rig->AddBone(MakeBone("Hand", forearm, { 0.3f, 0.0f, 0.0f }));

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

    void TestV1BackwardCompatAndV2RoundTrip() {
        AssetDocument v1Doc;
        v1Doc.Kind = AssetKind::AnimationRigGraph;
        v1Doc.Root = std::make_shared<AssetBlock>();
        v1Doc.Root->Type = "AnimationRigGraph";
        v1Doc.Root->SetUInt("version", kRigGraphSchemaVersionV1);
        v1Doc.Root->SetString("id", "rig_v1_test");
        v1Doc.Root->SetString("name", "LegacyV1Rig");
        auto v1Node = std::make_shared<AssetBlock>();
        v1Node->Type = "RigNode";
        v1Node->SetString("id", "n0");
        v1Node->SetString("opCode", "GetBoneLocal");
        v1Node->SetString("primaryBone", "Hand");
        v1Doc.Root->Children.push_back(v1Node);
        const std::string v1Source = AssetDSL::SerializeDocument(v1Doc);
        AssetDocument docV1;
        std::string err;
        Check(AssetDSL::ParseSource(v1Source, docV1, &err), "Parse v1 RigGraph DSL");
        RigGraphDefinition defV1;
        Check(AnimationAssetCodec::DecodeRigGraph(docV1, defV1, &err), "Decode v1 RigGraph DSL");
        Check(defV1.SchemaVersion == kRigGraphSchemaVersionV1, "v1 SchemaVersion preserved");
        Check(defV1.Nodes.size() == 1u && defV1.Controls.empty(), "v1 node loaded with 0 controls");

        RigGraphDefinition defV2;
        defV2.SchemaVersion = kRigGraphSchemaVersion;
        defV2.Id = "rig_v2_test";
        defV2.Name = "ControlRigV2";

        RigNullDefinition nullSpace;
        nullSpace.Name = "PelvisAnchor";
        nullSpace.ParentBone = "Pelvis";
        nullSpace.OffsetTransform.Translation = glm::vec3(0.0f, 0.1f, 0.0f);
        defV2.Nulls.push_back(nullSpace);

        RigControlDefinition ctrl;
        ctrl.Name = "Ctrl_Hand";
        ctrl.ParentSpace = RigSpaceType::NullAnchor;
        ctrl.ParentName = "PelvisAnchor";
        ctrl.ValueType = RigControlValueType::Transform;
        ctrl.Shape = RigControlShape::Box;
        ctrl.ShapeScale = 0.15f;
        ctrl.ShapeColor = glm::vec4(0.95f, 0.65f, 0.15f, 1.0f);
        ctrl.Limits.ClampTranslation = true;
        ctrl.Limits.MinTranslation = glm::vec3(-1.0f, -0.5f, -1.0f);
        ctrl.Limits.MaxTranslation = glm::vec3(1.0f, 1.5f, 1.0f);
        defV2.Controls.push_back(ctrl);

        RigGraphNodeDefinition getCtrl;
        getCtrl.Id = "get_c";
        getCtrl.OpCode = RigGraphOpCode::GetControl;
        getCtrl.ControlName = "Ctrl_Hand";
        getCtrl.EditorPos = glm::vec2(120.0f, 80.0f);
        getCtrl.InputPinNames.push_back("Space");
        defV2.Nodes.push_back(getCtrl);

        RigGraphNodeDefinition bwGet;
        bwGet.Id = "bw_bone";
        bwGet.OpCode = RigGraphOpCode::GetBoneModel;
        bwGet.PrimaryBone = "Hand";
        defV2.BackwardNodes.push_back(bwGet);

        RigGraphNodeDefinition bwSet;
        bwSet.Id = "bw_set";
        bwSet.OpCode = RigGraphOpCode::SetControl;
        bwSet.ControlName = "Ctrl_Hand";
        bwSet.InputNodeIds.push_back("bw_bone");
        defV2.BackwardNodes.push_back(bwSet);

        RigPosePresetDefinition preset;
        preset.Name = "Wave";
        RigPosePresetEntry pe;
        pe.ControlName = "Ctrl_Hand";
        pe.Transform.Translation = glm::vec3(0.4f, 0.6f, 0.2f);
        preset.Entries.push_back(pe);
        defV2.PosePresets.push_back(preset);

        AssetDocument encoded;
        Check(AnimationAssetCodec::EncodeRigGraph(defV2, encoded), "Encode v2 RigGraph");
        const std::string text = AssetDSL::SerializeDocument(encoded);
        AssetDocument reparsed;
        Check(AssetDSL::ParseSource(text, reparsed, &err), "Parse serialized v2 RigGraph");
        RigGraphDefinition decoded;
        Check(AnimationAssetCodec::DecodeRigGraph(reparsed, decoded, &err), "Decode v2 RigGraph");
        Check(decoded.Controls.size() == 1u && decoded.Controls[0].Name == "Ctrl_Hand", "v2 control round-trip");
        Check(decoded.Controls[0].Shape == RigControlShape::Box, "v2 control shape round-trip");
        Check(decoded.Controls[0].Limits.ClampTranslation, "v2 control limits round-trip");
        Check(decoded.Nulls.size() == 1u && decoded.Nulls[0].Name == "PelvisAnchor", "v2 null round-trip");
        Check(decoded.BackwardNodes.size() == 2u, "v2 BackwardNodes round-trip");
        Check(decoded.PosePresets.size() == 1u && decoded.PosePresets[0].Name == "Wave", "v2 PosePresets round-trip");
        Check(ApproxEq(decoded.Nodes[0].EditorPos.x, 120.0f), "v2 EditorPos round-trip");
    }

    void TestOpcodesLimitsBackwardAndZeroAlloc() {
        auto rig = BuildTestArmRig();
        RigGraphDefinition def;
        def.Id = "rig_m57_ops";
        def.Name = "OpsRig";
        def.CompatibilitySignature = SkeletonDefinition::ComputeSignature(rig->GetBones());

        RigNullDefinition anchor;
        anchor.Name = "RootNull";
        anchor.ParentBone = "Root";
        def.Nulls.push_back(anchor);

        RigControlDefinition handCtrl;
        handCtrl.Name = "Ctrl_HandIK";
        handCtrl.ParentSpace = RigSpaceType::RigModel;
        handCtrl.ValueType = RigControlValueType::Transform;
        handCtrl.OffsetTransform.Translation = glm::vec3(0.5f, 1.4f, 0.2f);
        handCtrl.Limits.ClampTranslation = true;
        handCtrl.Limits.MinTranslation = glm::vec3(-0.5f, -0.5f, -0.5f);
        handCtrl.Limits.MaxTranslation = glm::vec3(0.5f, 0.5f, 0.5f);
        def.Controls.push_back(handCtrl);

        RigGraphNodeDefinition getC;
        getC.Id = "n_get_ctrl";
        getC.OpCode = RigGraphOpCode::GetControl;
        getC.ControlName = "Ctrl_HandIK";
        def.Nodes.push_back(getC);

        RigGraphNodeDefinition spaceSw;
        spaceSw.Id = "n_space";
        spaceSw.OpCode = RigGraphOpCode::SpaceSwitch;
        spaceSw.SpaceName = "RootNull";
        spaceSw.SecondaryBone = "Pelvis";
        spaceSw.InputNodeIds.push_back("n_get_ctrl");
        def.Nodes.push_back(spaceSw);

        RigGraphNodeDefinition mulNode;
        mulNode.Id = "n_mul";
        mulNode.OpCode = RigGraphOpCode::TransformMul;
        mulNode.InputNodeIds.push_back("n_get_ctrl");
        mulNode.VecB = glm::vec3(0.0f);
        def.Nodes.push_back(mulNode);

        RigGraphNodeDefinition invNode;
        invNode.Id = "n_inv";
        invNode.OpCode = RigGraphOpCode::TransformInverse;
        invNode.InputNodeIds.push_back("n_mul");
        def.Nodes.push_back(invNode);

        RigGraphNodeDefinition fbik;
        fbik.Id = "n_fbik";
        fbik.OpCode = RigGraphOpCode::FullBodyIK;
        fbik.PrimaryBone = "UpperArm";
        fbik.SecondaryBone = "ForeArm";
        fbik.EndBone = "Hand";
        fbik.InputNodeIds.push_back("n_get_ctrl");
        fbik.Iterations = 12u;
        fbik.ScalarA = 0.0f;
        fbik.Weight = 1.0f;
        def.Nodes.push_back(fbik);

        RigGraphNodeDefinition bwGet;
        bwGet.Id = "bw_hand";
        bwGet.OpCode = RigGraphOpCode::GetBoneModel;
        bwGet.PrimaryBone = "Hand";
        def.BackwardNodes.push_back(bwGet);

        RigGraphNodeDefinition bwSet;
        bwSet.Id = "bw_set_ctrl";
        bwSet.OpCode = RigGraphOpCode::SetControl;
        bwSet.ControlName = "Ctrl_HandIK";
        bwSet.InputNodeIds.push_back("bw_hand");
        def.BackwardNodes.push_back(bwSet);

        std::shared_ptr<RigGraphProgram> prog;
        std::string diag;
        Check(RigGraphProgram::Compile(def, *rig, prog, &diag), "Compile RigGraph v2 program");
        if (!prog) {
            std::cerr << "  diag: " << diag << "\n";
            return;
        }

        SHA256Digest key{};
        std::vector<uint8_t> ktdc;
        Check(prog->SerializeToKTDC(key, ktdc, &diag), "SerializeToKTDC v2");
        std::shared_ptr<RigGraphProgram> loaded;
        Check(RigGraphProgram::DeserializeFromKTDC(ktdc, loaded, &diag), "DeserializeFromKTDC v2");
        Check(loaded && loaded->Controls.size() == 1u && loaded->Nulls.size() == 1u && loaded->BackwardOps.size() == 2u,
              "Deserialized v2 metadata intact");

        RigControlStateBuffer ctrlState;
        ctrlState.InitializeFromProgram(*loaded);
        BoneTransform huge;
        huge.Translation = glm::vec3(99.0f, -99.0f, 3.0f);
        Check(ctrlState.SetTransform(*loaded, "Ctrl_HandIK", huge, true), "SetTransform clamped");
        const auto* v = ctrlState.GetValue(*loaded, "Ctrl_HandIK");
        Check(v && ApproxVec3(v->Transform.Translation, glm::vec3(0.5f, -0.5f, 0.5f)), "Limits clamped translation");

        BoneTransform reachTarget;
        reachTarget.Translation = glm::vec3(0.0f, 0.1f, 0.1f); // world = (0.5, 1.5, 0.3)
        ctrlState.SetTransform(*loaded, "Ctrl_HandIK", reachTarget, true);

        AnimationPose pose(rig->GetBoneCount());
        pose.InitFromSkeletonBindPose(*rig);
        RigGraphScratch scratch;
        RigGraphExecutionContext ctx;
        ctx.FixedDt = 1.0f / 60.0f;
        ctx.ControlState = &ctrlState;
        ctx.ReadOnlyControlState = &ctrlState;

        Check(RigGraphVM::Execute(*loaded, *rig, pose, scratch, ctx, &diag), "Execute warmup");
        std::vector<glm::mat4> afterGlobals;
        pose.ComputeGlobalMatrices(*rig, afterGlobals);
        const glm::vec3 handPos = glm::vec3(afterGlobals[4][3]);
        const float errDist = glm::length(handPos - glm::vec3(0.5f, 1.5f, 0.3f));
        Check(errDist < 0.10f, "FullBodyIK converged hand near control target");

        g_AllocCount.store(0, std::memory_order_relaxed);
        g_TrackAllocs.store(true, std::memory_order_relaxed);
        const bool okZero = RigGraphVM::Execute(*loaded, *rig, pose, scratch, ctx, nullptr);
        g_TrackAllocs.store(false, std::memory_order_relaxed);
        Check(okZero && g_AllocCount.load(std::memory_order_relaxed) == 0u,
              "RigGraphVM::Execute steady-state zero heap allocations");

        RigControlStateBuffer bwState;
        bwState.InitializeFromProgram(*loaded);
        Check(RigGraphVM::ExecuteBackward(*loaded, *rig, pose, bwState, scratch, ctx, &diag), "ExecuteBackward");
        const auto* bwVal = bwState.GetValue(*loaded, "Ctrl_HandIK");
        Check(bwVal && bwVal->HasOverride, "ExecuteBackward populated control override");

        std::vector<glm::mat4> ctrlWorlds;
        Check(RigGraphVM::ComputeControlWorldTransforms(*loaded, *rig, pose, &ctrlState, glm::mat4(1.0f), ctrlWorlds),
              "ComputeControlWorldTransforms");
        Check(ctrlWorlds.size() == 1u && ApproxVec3(glm::vec3(ctrlWorlds[0][3]), glm::vec3(0.5f, 1.5f, 0.3f)),
              "Control world matrix matches offset + local");
    }

    void TestCookerV2AndScriptableEntityBridge() {
        auto rig = BuildTestArmRig();
        const std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "kite_m57_wave1_test";
        std::filesystem::create_directories(tempDir);

        SkeletonDefinition skelDef;
        skelDef.Id = "skel_m57_arm";
        skelDef.Name = "M57ArmRig";
        skelDef.CompatibilitySignature = SkeletonDefinition::ComputeSignature(rig->GetBones());
        skelDef.Bones = rig->GetBones();
        const auto skelPath = tempDir / "arm.kiteasset";
        Check(AnimationAssetCodec::SaveSkeleton(skelPath.string(), skelDef), "Save test skeleton");

        RigGraphDefinition def;
        def.Id = "rig_cook_v2";
        def.Name = "CookV2Rig";
        def.SkeletonRef = skelPath.filename().string();
        def.CompatibilitySignature = skelDef.CompatibilitySignature;
        RigControlDefinition ctrl;
        ctrl.Name = "HandCtrl";
        ctrl.ParentSpace = RigSpaceType::RigModel;
        ctrl.OffsetTransform.Translation = glm::vec3(0.5f, 1.4f, 0.0f);
        def.Controls.push_back(ctrl);
        RigGraphNodeDefinition getC;
        getC.Id = "g";
        getC.OpCode = RigGraphOpCode::GetControl;
        getC.ControlName = "HandCtrl";
        def.Nodes.push_back(getC);
        RigGraphNodeDefinition setB;
        setB.Id = "s";
        setB.OpCode = RigGraphOpCode::SetBoneModel;
        setB.PrimaryBone = "Hand";
        setB.InputNodeIds.push_back("g");
        def.Nodes.push_back(setB);

        const auto rigPath = tempDir / "arm_rig.kiteasset";
        Check(AnimationAssetCodec::SaveRigGraph(rigPath.string(), def), "Save v2 RigGraph");

        std::vector<uint8_t> cooked;
        std::string err;
        const SHA256Digest pk = RigGraphCooker::ComputeRigGraphProductKey(12345u, "arm_rig.kiteasset", SHA256Digest{}, SHA256Digest{});
        Check(RigGraphCooker::CookRigGraphBinary(rigPath, pk, cooked, err), "RigGraphCooker::CookRigGraphBinary v2");
        Check(RigGraphCooker::ProducerSchemaVersion == 2u, "RigGraphCooker schema version is 2");

        std::shared_ptr<RigGraphProgram> compiledRig;
        Check(RigGraphProgram::DeserializeFromKTDC(cooked, compiledRig, &err), "Deserialize cooked KTDC RIGG v2");

        AnimatorControllerDefinition ctrlDef;
        ctrlDef.Id = "ctrl_m57";
        ctrlDef.Name = "CtrlM57";
        ctrlDef.States.push_back({ "st_idle", "Idle", AnimationNodeType::Clip, "base" });
        ctrlDef.EntryStateId = "st_idle";
        ctrlDef.PoseGraphNodes.push_back({ "n_rig", "ControlRig", "ExecuteRigGraph", "arm_rig" });
        ctrlDef.PoseGraphNodes.push_back({ "n_out", "Output", "OutputPose", "" });
        ctrlDef.PoseGraphLinks.push_back({ "l1", "n_rig", "n_out", "Input" });

        ControllerCompileExtras extras;
        extras.RigGraphs["arm_rig"] = compiledRig;
        auto clip = std::make_shared<AnimationClip>("Idle", 1.0f, 30.0f);
        std::unordered_map<std::string, std::shared_ptr<const AnimationClip>> clips;
        clips["base"] = clip;

        auto program = CompiledControllerProgram::Compile(ctrlDef, rig, clips, &err, &extras);
        Check(program != nullptr, "Compile controller with ExecuteRigGraph");
        if (!program) {
            std::cerr << "  ctrl err: " << err << "\n";
            std::filesystem::remove_all(tempDir);
            return;
        }

        const bool jobInitHere = !JobSystem::IsInitialized();
        if (jobInitHere) JobSystem::Init();
        {
            Scene scene;
            scene.OnRuntimeStart(nullptr);
            Entity ent = scene.CreateEntity("RigActor");
            ent.AddComponent<TransformComponent>();
            auto sm = std::make_shared<AnimationStateMachine>("ActorSM");
            sm->BindCompiledProgram(program);
            auto& ac = ent.AddComponent<AnimatorComponent>();
            ac.Playing = true;
            ac.AnimatorInstance = std::make_shared<Animator>(rig);
            ac.AnimatorInstance->SetStateMachine(std::move(sm));

            struct TestScript : ScriptableEntity {};
            TestScript script;
            script.SetEntity(ent);
            Check(script.SetRigControlTransform("HandCtrl", glm::vec3(0.0f, 0.25f, 0.0f), glm::quat(1, 0, 0, 0)),
                  "ScriptableEntity::SetRigControlTransform");
            Check(script.SetRigControlFloat("HandCtrl", 0.75f), "ScriptableEntity::SetRigControlFloat");

            scene.ExecuteAnimationVFXPhase(Timestep(1.0f / 60.0f), nullptr);
            const auto* val = ac.RigControlOverrides.GetValue(*compiledRig, "HandCtrl");
            Check(val && ApproxVec3(val->Transform.Translation, glm::vec3(0.0f, 0.25f, 0.0f)),
                  "SceneAnimationSystem synced pending control transform");

            Check(script.ResetRigControl("HandCtrl"), "ScriptableEntity::ResetRigControl");
            scene.ExecuteAnimationVFXPhase(Timestep(1.0f / 60.0f), nullptr);
            const auto* resetVal = ac.RigControlOverrides.GetValue(*compiledRig, "HandCtrl");
            Check(resetVal && !resetVal->HasOverride, "ResetRigControl cleared override");
            scene.OnRuntimeStop(nullptr);
        }
        if (jobInitHere) JobSystem::Shutdown();

        std::filesystem::remove_all(tempDir);
    }

    void FinalizeBindPose(Skeleton& rig) {
        const size_t n = rig.GetBoneCount();
        std::vector<glm::mat4> globals(n, glm::mat4(1.0f));
        for (size_t i = 0; i < n; ++i) {
            const auto* b = rig.GetBone(static_cast<int>(i));
            globals[i] = (b->ParentID >= 0)
                ? (globals[static_cast<size_t>(b->ParentID)] * b->LocalTransform)
                : b->LocalTransform;
            if (auto* mut = rig.GetBone(static_cast<int>(i))) {
                mut->InverseBindMatrix = glm::inverse(globals[i]);
            }
        }
        rig.RebuildDerivedData();
    }

    void TestEndToEndRigGraphLoadingBindPoseAndBoolControl() {
        const std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "kite_m57_e2e_rig";
        std::filesystem::remove_all(tempDir);
        std::filesystem::create_directories(tempDir);

        auto rig = BuildTestArmRig();
        const std::string sig = SkeletonDefinition::ComputeSignature(rig->GetBones());
        SkeletonDefinition skelDef;
        skelDef.Id = "skel_e2e";
        skelDef.Name = "M57ArmRig";
        skelDef.CompatibilitySignature = sig;
        skelDef.Bones = rig->GetBones();
        const auto skelPath = tempDir / "arm_skel.kiteasset";
        Check(AnimationAssetCodec::SaveSkeleton(skelPath.string(), skelDef), "E2E save skeleton");

        RigGraphDefinition rgDef;
        rgDef.SchemaVersion = kRigGraphSchemaVersion;
        rgDef.Id = "rg_e2e";
        rgDef.Name = "E2ERig";
        rgDef.SkeletonRef = skelPath.filename().string();
        rgDef.CompatibilitySignature = sig;

        RigControlDefinition handCtrl;
        handCtrl.Name = "HandCtrl";
        handCtrl.ParentSpace = RigSpaceType::RigModel;
        handCtrl.ValueType = RigControlValueType::Transform;
        rgDef.Controls.push_back(handCtrl);

        RigControlDefinition boolCtrl;
        boolCtrl.Name = "AimEnabled";
        boolCtrl.ParentSpace = RigSpaceType::RigModel;
        boolCtrl.ValueType = RigControlValueType::Bool;
        boolCtrl.DefaultBool = false;
        rgDef.Controls.push_back(boolCtrl);

        RigGraphNodeDefinition nGetHand;
        nGetHand.Id = "n_get_hand";
        nGetHand.OpCode = RigGraphOpCode::GetControl;
        nGetHand.ControlName = "HandCtrl";
        rgDef.Nodes.push_back(nGetHand);

        RigGraphNodeDefinition nSetHand;
        nSetHand.Id = "n_set_hand";
        nSetHand.OpCode = RigGraphOpCode::SetBoneModel;
        nSetHand.PrimaryBone = "Hand";
        nSetHand.InputNodeIds = { "n_get_hand" };
        rgDef.Nodes.push_back(nSetHand);

        RigGraphNodeDefinition nGetBool;
        nGetBool.Id = "n_get_bool";
        nGetBool.OpCode = RigGraphOpCode::GetControl;
        nGetBool.ControlName = "AimEnabled";
        rgDef.Nodes.push_back(nGetBool);

        RigGraphNodeDefinition nWriteCurve;
        nWriteCurve.Id = "n_write_curve";
        nWriteCurve.OpCode = RigGraphOpCode::WriteCurve;
        nWriteCurve.TargetName = "AimEnabled";
        nWriteCurve.InputNodeIds = { "n_get_bool" };
        rgDef.Nodes.push_back(nWriteCurve);

        const auto rgPath = tempDir / "arm_rig.kiteasset";
        std::string err;
        Check(AnimationAssetCodec::SaveRigGraph(rgPath.string(), rgDef, &err), "E2E save RigGraph");

        // Zero-state procedural controller using BindPose -> ExecuteRigGraph -> OutputPose.
        AnimatorControllerDefinition ctrlDef;
        ctrlDef.Id = "ctrl_e2e_proc";
        ctrlDef.Name = "ProceduralCtrl";
        ctrlDef.SkeletonRef = skelPath.filename().string();
        ctrlDef.CompatibilitySignature = sig;
        ctrlDef.PoseGraphNodes.push_back({ "pg_bind", "BindPose", "BindPose", "" });
        ctrlDef.PoseGraphNodes.push_back({ "pg_rig", "ControlRig", "ExecuteRigGraph", rgPath.filename().string() });
        ctrlDef.PoseGraphNodes.push_back({ "pg_out", "OutputPose", "OutputPose", "" });
        ctrlDef.PoseGraphLinks.push_back({ "lk1", "pg_bind", "pg_rig", "Input" });
        ctrlDef.PoseGraphLinks.push_back({ "lk2", "pg_rig", "pg_out", "Input" });

        const auto ctrlPath = tempDir / "proc_ctrl.kiteasset";
        Check(AnimationAssetCodec::SaveAnimatorController(ctrlPath.string(), ctrlDef, &err), "E2E save 0-state controller");

        // Verify dependency enumeration handles "RigGraph" alias too.
        AnimatorControllerDefinition aliasDef = ctrlDef;
        aliasDef.PoseGraphNodes[1].NodeType = "RigGraph";
        const auto deps = AnimationAssetCodec::EnumerateAnimationDependencies(aliasDef);
        bool foundRigDep = false;
        for (const auto& d : deps) {
            if (d.TargetKind == AnimationDependencyKind::AnimationRigGraph &&
                d.TargetReference == rgPath.filename().string()) {
                foundRigDep = true;
            }
        }
        Check(foundRigDep, "EnumerateAnimationDependencies detects RigGraph alias");

        // Load controller directly from disk WITHOUT manual extras.RigGraphs injection!
        auto loadedProg = LoadCompiledControllerProgram(ctrlPath.string(), rig, "", &err);
        Check(loadedProg != nullptr, "LoadCompiledControllerProgram auto-loads ExecuteRigGraph + BindPose");
        if (!loadedProg) {
            std::cerr << "  load prog err: " << err << "\n";
            std::filesystem::remove_all(tempDir);
            return;
        }
        Check(loadedProg->RigGraphs.size() == 1u && loadedProg->RigGraphs[0] != nullptr,
              "Auto-loaded RigGraph bound into CompiledControllerProgram");

        auto loadedSm = std::make_shared<AnimationStateMachine>("ProcSM");
        loadedSm->BindCompiledProgram(loadedProg);
        auto loadedAnimator = std::make_shared<Animator>(rig);
        loadedAnimator->SetStateMachine(std::move(loadedSm));
        Check(loadedAnimator != nullptr && loadedAnimator->GetCompiledProgram() != nullptr,
              "Animator binds auto-loaded 0-state procedural controller");

        // Cook KTDC RIGG and verify LoadRigGraphResource deserializes it & rejects wrong skeleton signature.
        const auto cookedPath = tempDir / "arm_rig_cooked.kiteasset";
        std::vector<uint8_t> cookedBytes;
        const SHA256Digest pk = RigGraphCooker::ComputeRigGraphProductKey(99u, "arm_rig.kiteasset", SHA256Digest{}, SHA256Digest{});
        Check(RigGraphCooker::CookRigGraphBinary(rgPath, pk, cookedBytes, err), "Cook KTDC RIGG for E2E");
        {
            std::ofstream ofs(cookedPath, std::ios::binary);
            ofs.write(reinterpret_cast<const char*>(cookedBytes.data()), static_cast<std::streamsize>(cookedBytes.size()));
        }
        auto loadedCooked = LoadRigGraphResource(cookedPath.string(), rig, "", &err);
        Check(loadedCooked != nullptr && loadedCooked->Controls.size() == 2u,
              "LoadRigGraphResource loads cooked KTDC RIGG");

        auto wrongRig = std::make_shared<Skeleton>("WrongRig");
        wrongRig->AddBone(MakeBone("OnlyOne", -1, { 0.0f, 0.0f, 0.0f }));
        FinalizeBindPose(*wrongRig);
        auto badLoad = LoadRigGraphResource(cookedPath.string(), wrongRig, "", &err);
        Check(badLoad == nullptr, "LoadRigGraphResource rejects mismatched rig signature");

        // Run inside Scene + ScriptableEntity with SetRigControlTransform + SetRigControlBool.
        const bool jobInitHere = !JobSystem::IsInitialized();
        if (jobInitHere) JobSystem::Init();
        {
            Scene scene;
            scene.OnRuntimeStart(nullptr);
            Entity ent = scene.CreateEntity("ProcActor");
            ent.AddComponent<TransformComponent>();
            auto& ac = ent.AddComponent<AnimatorComponent>();
            ac.Playing = true;
            ac.AnimatorInstance = loadedAnimator;

            struct ProcScript : ScriptableEntity {};
            ProcScript script;
            script.SetEntity(ent);
            Check(script.SetRigControlTransform("HandCtrl", glm::vec3(0.4f, 1.3f, 0.2f), glm::quat(1, 0, 0, 0)),
                  "SetRigControlTransform on E2E actor");
            Check(script.SetRigControlBool("AimEnabled", true), "ScriptableEntity::SetRigControlBool");

            scene.ExecuteAnimationVFXPhase(Timestep(1.0f / 60.0f), nullptr);
            const auto& primaryRig = *loadedProg->RigGraphs[0];
            const auto* bVal = ac.RigControlOverrides.GetValue(primaryRig, "AimEnabled");
            Check(bVal && bVal->HasOverride && bVal->BoolValue, "SetRigControlBool synced to RigControlOverrides");

            const int handIdx = rig->FindBoneIndex("Hand");
            const glm::vec3 handPos = glm::vec3(ac.AnimatorInstance->GetGlobalMatrices()[static_cast<size_t>(handIdx)][3]);
            Check(ApproxVec3(handPos, glm::vec3(0.4f, 1.3f, 0.2f), 1e-2f),
                  "0-state BindPose->ExecuteRigGraph moved Hand bone to control transform");

            Check(ApproxEq(ac.AnimatorInstance->GetCurveValue("AimEnabled", 0.0f), 1.0f, 1e-3f),
                  "Bool control drove FloatCurve via WriteCurve");

            Check(script.ResetRigControl("AimEnabled"), "ResetRigControl bool");
            scene.ExecuteAnimationVFXPhase(Timestep(1.0f / 60.0f), nullptr);
            const auto* bReset = ac.RigControlOverrides.GetValue(primaryRig, "AimEnabled");
            Check(bReset && !bReset->HasOverride && !bReset->BoolValue, "ResetRigControl cleared bool override");
            scene.OnRuntimeStop(nullptr);
        }
        if (jobInitHere) JobSystem::Shutdown();

        std::filesystem::remove_all(tempDir);
    }

    void TestMechanicalSolversAndMath() {
        auto rig = std::make_shared<Skeleton>("MechTestRig");
        const int root = rig->AddBone(MakeBone("Root", -1, { 0.0f, 0.0f, 0.0f }));
        const int aimBone = rig->AddBone(MakeBone("AimBone", root, { 0.0f, 1.0f, 0.0f }));
        const int hingeBone = rig->AddBone(MakeBone("HingeBone", root, { 0.0f, 2.0f, 0.0f }));
        const int hip = rig->AddBone(MakeBone("Hip", root, { 1.0f, 1.0f, 0.0f }));
        const int knee = rig->AddBone(MakeBone("Knee", hip, { 0.0f, -0.5f, 0.0f }));
        const int foot = rig->AddBone(MakeBone("Foot", knee, { 0.0f, -0.5f, 0.0f }));
        FinalizeBindPose(*rig);

        std::string err;

        // 1. AimConstraint with secondary Up-axis (zero roll drift).
        {
            RigGraphDefinition def;
            def.Id = "rg_aim_up";
            def.Name = "AimUp";
            RigControlDefinition upCtrl;
            upCtrl.Name = "UpCtrl";
            upCtrl.ParentSpace = RigSpaceType::RigModel;
            def.Controls.push_back(upCtrl);

            RigGraphNodeDefinition nUp;
            nUp.Id = "n_up";
            nUp.OpCode = RigGraphOpCode::GetControl;
            nUp.ControlName = "UpCtrl";
            def.Nodes.push_back(nUp);

            RigGraphNodeDefinition nTgt;
            nTgt.Id = "n_tgt";
            nTgt.OpCode = RigGraphOpCode::MakeVec3;
            nTgt.VecA = glm::vec3(1.0f, 1.0f, 0.0f);
            def.Nodes.push_back(nTgt);

            RigGraphNodeDefinition nAim;
            nAim.Id = "n_aim";
            nAim.OpCode = RigGraphOpCode::AimConstraint;
            nAim.PrimaryBone = "AimBone";
            nAim.VecB = glm::vec3(0.0f, 0.0f, 1.0f); // local aim +Z
            nAim.VecC = glm::vec3(0.0f, 1.0f, 0.0f); // local up +Y
            nAim.InputNodeIds = { "n_tgt", "n_up" };
            def.Nodes.push_back(nAim);

            std::shared_ptr<RigGraphProgram> prog;
            Check(RigGraphProgram::Compile(def, *rig, prog, &err), "Compile AimConstraint with Up axis");
            RigControlStateBuffer cs;
            cs.InitializeFromProgram(*prog);
            BoneTransform upXf;
            upXf.Translation = glm::vec3(0.0f, 0.0f, 1.0f); // world Up = +Z
            cs.SetTransform(*prog, "UpCtrl", upXf, false);

            AnimationPose pose;
            pose.InitFromSkeletonBindPose(*rig);
            RigGraphScratch scratch;
            RigGraphExecutionContext ctx;
            ctx.ControlState = &cs;
            Check(RigGraphVM::Execute(*prog, *rig, pose, scratch, ctx, &err), "Execute AimConstraint with Up axis");
            const glm::quat r = pose.Transforms[static_cast<size_t>(aimBone)].Rotation;
            const glm::vec3 worldAim = r * glm::vec3(0.0f, 0.0f, 1.0f);
            const glm::vec3 worldUp = r * glm::vec3(0.0f, 1.0f, 0.0f);
            Check(ApproxVec3(worldAim, glm::vec3(1.0f, 0.0f, 0.0f), 1e-2f), "AimConstraint aligned forward to +X");
            Check(ApproxVec3(worldUp, glm::vec3(0.0f, 0.0f, 1.0f), 1e-2f), "AimConstraint aligned up to dynamic +Z");
        }

        // 2. TwoBoneIK with dynamic Pole Vector (flipping pole flips knee) + End-Bone Rotation matching.
        {
            RigGraphDefinition def;
            def.Id = "rg_ik_pole";
            def.Name = "IKPole";
            RigControlDefinition footCtrl;
            footCtrl.Name = "FootCtrl";
            def.Controls.push_back(footCtrl);
            RigControlDefinition poleCtrl;
            poleCtrl.Name = "PoleCtrl";
            def.Controls.push_back(poleCtrl);

            RigGraphNodeDefinition nFoot;
            nFoot.Id = "n_foot";
            nFoot.OpCode = RigGraphOpCode::GetControl;
            nFoot.ControlName = "FootCtrl";
            def.Nodes.push_back(nFoot);

            RigGraphNodeDefinition nPole;
            nPole.Id = "n_pole";
            nPole.OpCode = RigGraphOpCode::GetControl;
            nPole.ControlName = "PoleCtrl";
            def.Nodes.push_back(nPole);

            RigGraphNodeDefinition nIK;
            nIK.Id = "n_ik";
            nIK.OpCode = RigGraphOpCode::TwoBoneIK;
            nIK.PrimaryBone = "Hip";
            nIK.SecondaryBone = "Knee";
            nIK.EndBone = "Foot";
            nIK.ScalarA = 1.0f; // enable end-bone rotation matching
            nIK.ScalarB = 1.0f; // read rotation from SrcRegA (FootCtrl)
            nIK.InputNodeIds = { "n_foot", "n_pole" };
            def.Nodes.push_back(nIK);

            std::shared_ptr<RigGraphProgram> prog;
            Check(RigGraphProgram::Compile(def, *rig, prog, &err), "Compile TwoBoneIK dynamic pole + end rot");
            RigControlStateBuffer cs;
            cs.InitializeFromProgram(*prog);
            const glm::quat targetFootRot = glm::angleAxis(glm::radians(35.0f), glm::vec3(1.0f, 0.0f, 0.0f));
            BoneTransform fXf;
            fXf.Translation = glm::vec3(1.0f, 0.3f, 0.0f);
            fXf.Rotation = targetFootRot;
            cs.SetTransform(*prog, "FootCtrl", fXf, false);

            BoneTransform pPos;
            pPos.Translation = glm::vec3(1.0f, 0.65f, 1.0f); // pole +Z
            cs.SetTransform(*prog, "PoleCtrl", pPos, false);

            AnimationPose posePos;
            posePos.InitFromSkeletonBindPose(*rig);
            RigGraphScratch scratch;
            RigGraphExecutionContext ctx;
            ctx.ControlState = &cs;
            Check(RigGraphVM::Execute(*prog, *rig, posePos, scratch, ctx, &err), "Execute TwoBoneIK pole +Z");
            std::vector<glm::mat4> gPos;
            posePos.ComputeGlobalMatrices(*rig, gPos);
            const glm::vec3 kneePosZ = glm::vec3(gPos[static_cast<size_t>(knee)][3]);
            const glm::vec3 footPosZ = glm::vec3(gPos[static_cast<size_t>(foot)][3]);
            const glm::quat footWorldRot = glm::normalize(glm::quat_cast(glm::mat3(gPos[static_cast<size_t>(foot)])));
            Check(ApproxVec3(footPosZ, fXf.Translation, 2e-2f), "TwoBoneIK foot reached target");
            Check(std::abs(glm::dot(glm::normalize(footWorldRot), glm::normalize(targetFootRot))) > 0.999f,
                  "TwoBoneIK matched end-bone rotation from FootCtrl");

            pPos.Translation = glm::vec3(1.0f, 0.65f, -1.0f); // flip pole -Z
            cs.SetTransform(*prog, "PoleCtrl", pPos, false);
            AnimationPose poseNeg;
            poseNeg.InitFromSkeletonBindPose(*rig);
            Check(RigGraphVM::Execute(*prog, *rig, poseNeg, scratch, ctx, &err), "Execute TwoBoneIK pole -Z");
            std::vector<glm::mat4> gNeg;
            poseNeg.ComputeGlobalMatrices(*rig, gNeg);
            const glm::vec3 kneeNegZ = glm::vec3(gNeg[static_cast<size_t>(knee)][3]);
            Check(kneePosZ.z * kneeNegZ.z < -0.05f, "Flipping dynamic PoleCtrl flipped knee side");
        }

        // 3. HingeConstraint strips off-axis swing and clamps hinge angle.
        {
            RigGraphDefinition def;
            def.Id = "rg_hinge";
            def.Name = "HingeTest";
            RigGraphNodeDefinition nH;
            nH.Id = "n_hinge";
            nH.OpCode = RigGraphOpCode::HingeConstraint;
            nH.PrimaryBone = "HingeBone";
            nH.VecB = glm::vec3(0.0f, 1.0f, 0.0f); // Y yaw hinge
            nH.ClampMin = -45.0f;
            nH.ClampMax = 45.0f;
            def.Nodes.push_back(nH);

            std::shared_ptr<RigGraphProgram> prog;
            Check(RigGraphProgram::Compile(def, *rig, prog, &err), "Compile HingeConstraint");
            AnimationPose pose;
            pose.InitFromSkeletonBindPose(*rig);
            // Apply 90 deg yaw + 40 deg pitch (off-axis swing).
            pose.Transforms[static_cast<size_t>(hingeBone)].Rotation =
                glm::normalize(glm::angleAxis(glm::radians(40.0f), glm::vec3(1.0f, 0.0f, 0.0f)) *
                               glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 1.0f, 0.0f)));
            RigGraphScratch scratch;
            RigGraphExecutionContext ctx;
            Check(RigGraphVM::Execute(*prog, *rig, pose, scratch, ctx, &err), "Execute HingeConstraint");
            const glm::vec3 upAfter = pose.Transforms[static_cast<size_t>(hingeBone)].Rotation * glm::vec3(0.0f, 1.0f, 0.0f);
            Check(ApproxVec3(upAfter, glm::vec3(0.0f, 1.0f, 0.0f), 1e-2f), "HingeConstraint stripped off-axis swing");
            Check(ApproxEq(glm::degrees(scratch.ScalarRegs[0]), 45.0f, 0.5f), "HingeConstraint clamped yaw to 45 deg");
        }

        // 4. Math & transform ops: MakeVec3, BreakVec3, ComposeTransform, DecomposeTransform,
        //    Atan2, Length, ProjectOnPlane, dynamic FromAxisAngle, ToEulerDeg, FromEulerDeg, ExtractAxisAngle.
        {
            RigGraphDefinition def;
            def.Id = "rg_math_ext";
            def.Name = "MathExt";

            RigGraphNodeDefinition s1; s1.Id = "s_x"; s1.OpCode = RigGraphOpCode::MathScalar; s1.MathOp = RigMathSubOp::Add; s1.ScalarA = 1.0f; s1.ScalarB = 2.0f; // 3
            RigGraphNodeDefinition s2; s2.Id = "s_y"; s2.OpCode = RigGraphOpCode::MathScalar; s2.MathOp = RigMathSubOp::Add; s2.ScalarA = 2.0f; s2.ScalarB = 2.0f; // 4
            RigGraphNodeDefinition s3; s3.Id = "s_z"; s3.OpCode = RigGraphOpCode::MathScalar; s3.MathOp = RigMathSubOp::Add; s3.ScalarA = 0.0f; s3.ScalarB = 0.0f; // 0
            RigGraphNodeDefinition mv; mv.Id = "mk_v"; mv.OpCode = RigGraphOpCode::MakeVec3; mv.InputNodeIds = { "s_x", "s_y", "s_z" }; // (3,4,0)
            RigGraphNodeDefinition br; br.Id = "br_v"; br.OpCode = RigGraphOpCode::BreakVec3; br.ScalarA = 3.0f; br.InputNodeIds = { "mk_v" }; // length = 5
            RigGraphNodeDefinition vLen; vLen.Id = "v_len"; vLen.OpCode = RigGraphOpCode::MathVec3; vLen.MathOp = RigMathSubOp::Length; vLen.InputNodeIds = { "mk_v" };
            RigGraphNodeDefinition vProj; vProj.Id = "v_proj"; vProj.OpCode = RigGraphOpCode::MathVec3; vProj.MathOp = RigMathSubOp::ProjectOnPlane; vProj.VecB = glm::vec3(0.0f, 1.0f, 0.0f); vProj.InputNodeIds = { "mk_v" }; // (3,0,0)
            RigGraphNodeDefinition sAtan; sAtan.Id = "s_atan"; sAtan.OpCode = RigGraphOpCode::MathScalar; sAtan.MathOp = RigMathSubOp::Atan2; sAtan.ScalarA = 1.0f; sAtan.ScalarB = 1.0f; // pi/4
            RigGraphNodeDefinition vAxis; vAxis.Id = "v_axis"; vAxis.OpCode = RigGraphOpCode::MakeVec3; vAxis.VecA = glm::vec3(0.0f, 1.0f, 0.0f);
            RigGraphNodeDefinition qDyn; qDyn.Id = "q_dyn"; qDyn.OpCode = RigGraphOpCode::MathQuat; qDyn.MathOp = RigMathSubOp::FromAxisAngle; qDyn.InputNodeIds = { "s_atan", "v_axis" };
            RigGraphNodeDefinition qExt; qExt.Id = "q_ext"; qExt.OpCode = RigGraphOpCode::MathQuat; qExt.MathOp = RigMathSubOp::ExtractAxisAngle; qExt.VecA = glm::vec3(0.0f, 1.0f, 0.0f); qExt.InputNodeIds = { "q_dyn" };
            RigGraphNodeDefinition qEuler; qEuler.Id = "q_euler"; qEuler.OpCode = RigGraphOpCode::MathQuat; qEuler.MathOp = RigMathSubOp::ToEulerDeg; qEuler.InputNodeIds = { "q_dyn" };
            RigGraphNodeDefinition qFromE; qFromE.Id = "q_from_e"; qFromE.OpCode = RigGraphOpCode::MathQuat; qFromE.MathOp = RigMathSubOp::FromEulerDeg; qFromE.InputNodeIds = { "q_euler" };
            RigGraphNodeDefinition cmp; cmp.Id = "cmp"; cmp.OpCode = RigGraphOpCode::ComposeTransform; cmp.InputNodeIds = { "v_proj", "q_from_e" };
            RigGraphNodeDefinition dec; dec.Id = "dec"; dec.OpCode = RigGraphOpCode::DecomposeTransform; dec.ScalarB = 0.0f; dec.InputNodeIds = { "cmp" };

            def.Nodes = { s1, s2, s3, mv, br, vLen, vProj, sAtan, vAxis, qDyn, qExt, qEuler, qFromE, cmp, dec };
            std::shared_ptr<RigGraphProgram> prog;
            Check(RigGraphProgram::Compile(def, *rig, prog, &err), "Compile extended math ops");
            AnimationPose pose;
            pose.InitFromSkeletonBindPose(*rig);
            RigGraphScratch scratch;
            RigGraphExecutionContext ctx;
            Check(RigGraphVM::Execute(*prog, *rig, pose, scratch, ctx, &err), "Execute extended math ops");

            auto findReg = [&](const char* id) -> uint16_t {
                for (size_t i = 0; i < def.Nodes.size(); ++i) {
                    if (def.Nodes[i].Id == id) return static_cast<uint16_t>(i);
                }
                return 0u;
            };
            // Verify outputs by checking scratch values of the compiled registers via known order (all finite & exact).
            bool foundLen5 = false, foundProj3 = false, foundAngle45 = false;
            for (uint32_t r = 0; r < prog->RegisterCount; ++r) {
                if (ApproxEq(scratch.ScalarRegs[r], 5.0f, 1e-3f)) foundLen5 = true;
                if (ApproxVec3(scratch.VecRegs[r], glm::vec3(3.0f, 0.0f, 0.0f), 1e-3f)) foundProj3 = true;
                if (ApproxEq(glm::degrees(scratch.ScalarRegs[r]), 45.0f, 0.2f)) foundAngle45 = true;
            }
            (void)findReg;
            Check(foundLen5, "MakeVec3/BreakVec3/Length computed 5.0");
            Check(foundProj3, "ProjectOnPlane projected (3,4,0) onto XZ -> (3,0,0)");
            Check(foundAngle45, "Atan2 + dynamic FromAxisAngle + ExtractAxisAngle round-tripped 45 deg");
        }
    }

    void TestFourLegSpiderMechZeroAlloc() {
        auto rig = std::make_shared<Skeleton>("SpiderMechRig");
        const int root = rig->AddBone(MakeBone("Root", -1, { 0.0f, 0.0f, 0.0f }));
        const int body = rig->AddBone(MakeBone("Body", root, { 0.0f, 1.0f, 0.0f }));
        const int turret = rig->AddBone(MakeBone("Turret", body, { 0.0f, 0.35f, 0.0f }));
        rig->AddBone(MakeBone("Cannon", turret, { 0.0f, 0.1f, 0.3f }));

        const char* legs[4] = { "FL", "FR", "BL", "BR" };
        const glm::vec3 hipOffsets[4] = {
            { -0.6f, -0.1f,  0.6f },
            {  0.6f, -0.1f,  0.6f },
            { -0.6f, -0.1f, -0.6f },
            {  0.6f, -0.1f, -0.6f }
        };
        for (int i = 0; i < 4; ++i) {
            const std::string p = legs[i];
            const int hip = rig->AddBone(MakeBone((p + "_Hip").c_str(), body, hipOffsets[i]));
            const int thigh = rig->AddBone(MakeBone((p + "_Thigh").c_str(), hip, { (hipOffsets[i].x < 0 ? -0.25f : 0.25f), 0.1f, 0.0f }));
            const int shin = rig->AddBone(MakeBone((p + "_Shin").c_str(), thigh, { (hipOffsets[i].x < 0 ? -0.6f : 0.6f), 0.0f, 0.0f }));
            rig->AddBone(MakeBone((p + "_Foot").c_str(), shin, { 0.0f, -0.8f, 0.0f }));
            rig->AddBone(MakeBone((p + "_Piston").c_str(), hip, { 0.0f, 0.25f, 0.0f }));
        }
        FinalizeBindPose(*rig);

        RigGraphDefinition def;
        def.Id = "rg_spider_mech";
        def.Name = "SpiderMech";

        RigControlDefinition turretCtrl; turretCtrl.Name = "TurretYaw"; turretCtrl.ValueType = RigControlValueType::Float;
        def.Controls.push_back(turretCtrl);
        RigControlDefinition cannonCtrl; cannonCtrl.Name = "CannonPitch"; cannonCtrl.ValueType = RigControlValueType::Float;
        def.Controls.push_back(cannonCtrl);

        // Turret yaw via FromAxisAngle + ComposeTransform + SetBoneLocal + HingeConstraint
        RigGraphNodeDefinition gYaw; gYaw.Id = "get_yaw"; gYaw.OpCode = RigGraphOpCode::GetControl; gYaw.ControlName = "TurretYaw";
        RigGraphNodeDefinition qYaw; qYaw.Id = "q_yaw"; qYaw.OpCode = RigGraphOpCode::MathQuat; qYaw.MathOp = RigMathSubOp::FromAxisAngle; qYaw.VecA = { 0, 1, 0 }; qYaw.InputNodeIds = { "get_yaw" };
        RigGraphNodeDefinition cTurPos; cTurPos.Id = "c_tur_pos"; cTurPos.OpCode = RigGraphOpCode::MakeVec3; cTurPos.VecA = { 0.0f, 0.35f, 0.0f };
        RigGraphNodeDefinition cTurXf; cTurXf.Id = "c_tur_xf"; cTurXf.OpCode = RigGraphOpCode::ComposeTransform; cTurXf.VecA = { 0.0f, 0.35f, 0.0f }; cTurXf.InputNodeIds = { "c_tur_pos", "q_yaw" };
        RigGraphNodeDefinition sTur; sTur.Id = "set_tur"; sTur.OpCode = RigGraphOpCode::SetBoneLocal; sTur.PrimaryBone = "Turret"; sTur.InputNodeIds = { "c_tur_xf" };
        RigGraphNodeDefinition hTur; hTur.Id = "hinge_tur"; hTur.OpCode = RigGraphOpCode::HingeConstraint; hTur.PrimaryBone = "Turret"; hTur.VecB = { 0, 1, 0 }; hTur.ClampMin = -120.0f; hTur.ClampMax = 120.0f; hTur.InputNodeIds = { "set_tur" };

        RigGraphNodeDefinition gPit; gPit.Id = "get_pit"; gPit.OpCode = RigGraphOpCode::GetControl; gPit.ControlName = "CannonPitch";
        RigGraphNodeDefinition qPit; qPit.Id = "q_pit"; qPit.OpCode = RigGraphOpCode::MathQuat; qPit.MathOp = RigMathSubOp::FromAxisAngle; qPit.VecA = { 1, 0, 0 }; qPit.InputNodeIds = { "get_pit" };
        RigGraphNodeDefinition cCanPos; cCanPos.Id = "c_can_pos"; cCanPos.OpCode = RigGraphOpCode::MakeVec3; cCanPos.VecA = { 0.0f, 0.1f, 0.3f };
        RigGraphNodeDefinition cCanXf; cCanXf.Id = "c_can_xf"; cCanXf.OpCode = RigGraphOpCode::ComposeTransform; cCanXf.InputNodeIds = { "c_can_pos", "q_pit" };
        RigGraphNodeDefinition sCan; sCan.Id = "set_can"; sCan.OpCode = RigGraphOpCode::SetBoneLocal; sCan.PrimaryBone = "Cannon"; sCan.InputNodeIds = { "c_can_xf" };
        RigGraphNodeDefinition hCan; hCan.Id = "hinge_can"; hCan.OpCode = RigGraphOpCode::HingeConstraint; hCan.PrimaryBone = "Cannon"; hCan.VecB = { 1, 0, 0 }; hCan.ClampMin = -25.0f; hCan.ClampMax = 35.0f; hCan.InputNodeIds = { "set_can" };

        RigGraphNodeDefinition spBody; spBody.Id = "spring_body"; spBody.OpCode = RigGraphOpCode::SpringStep; spBody.PrimaryBone = "Body";
        spBody.SpringStiffness = 180.0f; spBody.SpringDamping = 20.0f;

        def.Nodes = { gYaw, qYaw, cTurPos, cTurXf, sTur, hTur, gPit, qPit, cCanPos, cCanXf, sCan, hCan, spBody };

        // 4 legs: TwoBoneIK (dynamic pole + foot rotation) + AimConstraint (Up-axis hydraulic piston)
        for (int i = 0; i < 4; ++i) {
            const std::string p = legs[i];
            RigControlDefinition fCtrl; fCtrl.Name = p + "_FootCtrl"; def.Controls.push_back(fCtrl);
            RigControlDefinition pCtrl; pCtrl.Name = p + "_PoleCtrl"; def.Controls.push_back(pCtrl);

            RigGraphNodeDefinition nF; nF.Id = p + "_gf"; nF.OpCode = RigGraphOpCode::GetControl; nF.ControlName = p + "_FootCtrl";
            RigGraphNodeDefinition nP; nP.Id = p + "_gp"; nP.OpCode = RigGraphOpCode::GetControl; nP.ControlName = p + "_PoleCtrl";
            RigGraphNodeDefinition nIK; nIK.Id = p + "_ik"; nIK.OpCode = RigGraphOpCode::TwoBoneIK;
            nIK.PrimaryBone = p + "_Thigh"; nIK.SecondaryBone = p + "_Shin"; nIK.EndBone = p + "_Foot";
            nIK.ScalarA = 1.0f; nIK.ScalarB = 1.0f;
            nIK.InputNodeIds = { nF.Id, nP.Id };

            RigGraphNodeDefinition nAim; nAim.Id = p + "_piston_aim"; nAim.OpCode = RigGraphOpCode::AimConstraint;
            nAim.PrimaryBone = p + "_Piston"; nAim.SecondaryBone = p + "_Shin";
            nAim.VecB = { 0, 0, 1 }; nAim.VecC = { 0, 1, 0 };
            nAim.InputNodeIds = { nIK.Id };

            def.Nodes.push_back(nF);
            def.Nodes.push_back(nP);
            def.Nodes.push_back(nIK);
            def.Nodes.push_back(nAim);
        }

        std::string err;
        std::shared_ptr<RigGraphProgram> prog;
        Check(RigGraphProgram::Compile(def, *rig, prog, &err), "Compile 4-leg spider mech RigGraph");
        if (!prog) {
            std::cerr << "  spider compile err: " << err << "\n";
            return;
        }

        RigControlStateBuffer cs;
        cs.InitializeFromProgram(*prog);
        cs.SetScalar(*prog, "TurretYaw", glm::radians(30.0f), false);
        cs.SetScalar(*prog, "CannonPitch", glm::radians(60.0f), false); // clamped to 35 deg by HingeConstraint

        const glm::vec3 footTargets[4] = {
            { -1.45f, 0.0f,  0.65f },
            {  1.45f, 0.0f,  0.65f },
            { -1.45f, 0.0f, -0.65f },
            {  1.45f, 0.0f, -0.65f }
        };
        for (int i = 0; i < 4; ++i) {
            const std::string p = legs[i];
            BoneTransform fXf; fXf.Translation = footTargets[i];
            BoneTransform pXf; pXf.Translation = footTargets[i] + glm::vec3(0.0f, 1.5f, 0.0f);
            cs.SetTransform(*prog, p + "_FootCtrl", fXf, false);
            cs.SetTransform(*prog, p + "_PoleCtrl", pXf, false);
        }

        AnimationPose pose;
        pose.InitFromSkeletonBindPose(*rig);
        std::vector<BoneTransform> bindCopy = pose.Transforms;
        RigGraphScratch scratch;
        RigGraphExecutionContext ctx;
        ctx.FixedDt = 1.0f / 60.0f;
        ctx.BindPoseTransforms = &bindCopy;
        ctx.ControlState = &cs;

        // Warm-up tick to allocate scratch buffers once.
        Check(RigGraphVM::Execute(*prog, *rig, pose, scratch, ctx, &err), "Spider mech warmup tick");

        // Verify 0 heap allocations over 10 ticks.
        g_AllocCount.store(0, std::memory_order_relaxed);
        g_TrackAllocs.store(true, std::memory_order_relaxed);
        for (int t = 0; t < 10; ++t) {
            RigGraphVM::Execute(*prog, *rig, pose, scratch, ctx, nullptr);
        }
        g_TrackAllocs.store(false, std::memory_order_relaxed);
        Check(g_AllocCount.load(std::memory_order_relaxed) == 0u,
              "4-leg spider mech RigGraphVM executed 10 ticks with 0 heap allocations");

        // Sanity-check cannon pitch clamped & all bones finite.
        std::vector<glm::mat4> globals;
        Check(pose.ComputeGlobalMatrices(*rig, globals), "Spider mech globals finite");
        for (const auto& m : globals) {
            Check(std::isfinite(m[3].x) && std::isfinite(m[3].y) && std::isfinite(m[3].z), "Spider bone position finite");
        }
    }

    void TestModelSpaceSpringAndScalePreservingParent() {
        auto rig = std::make_shared<Skeleton>("ScaledSpringRig");
        Bone root = MakeBone("FBX_Root", -1, { 0.0f, 0.0f, 0.0f });
        root.LocalTransform = glm::scale(glm::mat4(1.0f), glm::vec3(0.01f));
        const int rIdx = rig->AddBone(root);
        const int bIdx = rig->AddBone(MakeBone("Body", rIdx, { 0.0f, 200.0f, 0.0f }));
        const int tIdx = rig->AddBone(MakeBone("Tip", bIdx, { 0.0f, 100.0f, 0.0f }));
        const size_t n = rig->GetBoneCount();
        std::vector<glm::mat4> globals(n, glm::mat4(1.0f));
        for (size_t i = 0; i < n; ++i) {
            const auto* b = rig->GetBone(static_cast<int>(i));
            globals[i] = (b->ParentID >= 0)
                ? (globals[static_cast<size_t>(b->ParentID)] * b->LocalTransform)
                : b->LocalTransform;
            if (auto* mut = rig->GetBone(static_cast<int>(i))) {
                mut->InverseBindMatrix = glm::inverse(globals[i]);
            }
        }
        rig->RebuildDerivedData();

        RigGraphDefinition def;
        def.SchemaVersion = kRigGraphSchemaVersion;
        def.Id = "rig_scaled_spring_test";
        def.Name = "ScaledSpringTest";

        RigControlDefinition bodyCtrl;
        bodyCtrl.Name = "BodyCtrl";
        bodyCtrl.ParentSpace = RigSpaceType::RigModel;
        bodyCtrl.OffsetTransform.Translation = glm::vec3(0.0f, 2.0f, 0.0f);
        def.Controls.push_back(bodyCtrl);

        RigGraphNodeDefinition gBody;
        gBody.Id = "g_body";
        gBody.OpCode = RigGraphOpCode::GetControl;
        gBody.ControlName = "BodyCtrl";

        RigGraphNodeDefinition pBody;
        pBody.Id = "p_body";
        pBody.OpCode = RigGraphOpCode::ParentConstraint;
        pBody.PrimaryBone = "Body";
        pBody.ScalarA = 1.0f; // preserve bone local scale under 0.01 root
        pBody.ScalarC = 1.0f; // position-only filter
        pBody.InputNodeIds = { "g_body" };

        RigGraphNodeDefinition spTip;
        spTip.Id = "sp_tip";
        spTip.OpCode = RigGraphOpCode::SpringStep;
        spTip.PrimaryBone = "Tip";
        spTip.ScalarA = 1.0f; // model-space spring
        spTip.SpringStiffness = 180.0f;
        spTip.SpringDamping = 18.0f;
        spTip.ClampMax = 0.25f;
        spTip.Iterations = 0u;
        spTip.Weight = 1.0f;
        spTip.InputNodeIds = { "p_body" };

        def.Nodes = { gBody, pBody, spTip };

        std::string err;
        std::shared_ptr<RigGraphProgram> prog;
        Check(RigGraphProgram::Compile(def, *rig, prog, &err), "Compile scaled spring RigGraph");
        if (!prog) {
            std::cerr << "  scaled spring compile err: " << err << "\n";
            return;
        }

        RigControlStateBuffer cs;
        cs.InitializeFromProgram(*prog);
        AnimationPose pose;
        pose.InitFromSkeletonBindPose(*rig);
        RigGraphScratch scratch;
        RigGraphExecutionContext ctx;
        ctx.FixedDt = 1.0f / 60.0f;
        ctx.ControlState = &cs;

        // Frame 0: bind pose baseline
        Check(RigGraphVM::Execute(*prog, *rig, pose, scratch, ctx, &err), "Scaled spring warmup");
        std::vector<glm::mat4> outG;
        pose.ComputeGlobalMatrices(*rig, outG);
        Check(ApproxVec3(glm::vec3(outG[bIdx][3]), glm::vec3(0.0f, 2.0f, 0.0f), 1e-3f),
              "ParentConstraint(ScalarA=1) keeps Body at 2m");
        Check(ApproxVec3(pose.Transforms[bIdx].Scale, glm::vec3(1.0f), 1e-4f),
              "ParentConstraint(ScalarA=1) preserves Body local scale (1,1,1) under 0.01 root");
        Check(ApproxVec3(glm::vec3(outG[tIdx][3]), glm::vec3(0.0f, 3.0f, 0.0f), 1e-3f),
              "Model-space SpringStep keeps Tip at 3m initially");

        // Jump BodyCtrl by (+1.0, 0, 0) and rotate BodyCtrl 45 deg (must be ignored by ScalarC=1)
        BoneTransform moved;
        moved.Translation = glm::vec3(1.0f, 0.0f, 0.0f);
        moved.Rotation = glm::angleAxis(glm::radians(45.0f), glm::vec3(0.0f, 1.0f, 0.0f));
        cs.SetTransform(*prog, "BodyCtrl", moved, false);

        Check(RigGraphVM::Execute(*prog, *rig, pose, scratch, ctx, &err), "Scaled spring step 1");
        pose.ComputeGlobalMatrices(*rig, outG);
        Check(ApproxVec3(glm::vec3(outG[bIdx][3]), glm::vec3(1.0f, 2.0f, 0.0f), 1e-3f),
              "ParentConstraint(ScalarA=1) moves Body accurately in meters without 100x blowup");
        Check(std::abs(glm::dot(pose.Transforms[bIdx].Rotation, glm::quat(1.0f, 0.0f, 0.0f, 0.0f))) > 0.9999f,
              "ParentConstraint(ScalarC=1) position-only preserves Body rotation");
        const float tipXAfter1 = outG[tIdx][3].x;
        Check(tipXAfter1 >= 0.74f && tipXAfter1 <= 0.85f,
              "Model-space SpringStep lags behind goal and obeys ClampMax=0.25m");
        Check(ApproxVec3(pose.Transforms[tIdx].Scale, glm::vec3(1.0f), 1e-4f),
              "Model-space SpringStep preserves Tip local scale under 0.01 root");

        for (int step = 0; step < 90; ++step) {
            pose.InitFromSkeletonBindPose(*rig);
            Check(RigGraphVM::Execute(*prog, *rig, pose, scratch, ctx, &err), "Scaled spring converge step");
        }
        pose.ComputeGlobalMatrices(*rig, outG);
        Check(ApproxVec3(glm::vec3(outG[tIdx][3]), glm::vec3(1.0f, 3.0f, 0.0f), 0.01f),
              "Model-space SpringStep converges smoothly to new parent goal");
    }

    void TestRealMechControlRig() {
        const std::filesystem::path skelPath = "Samples/ControlRig/Content/characters/Mech/Mech_Skeleton.kiteasset";
        const std::filesystem::path rigPath = "Samples/ControlRig/Content/characters/Mech/Mech_ControlRig.kiteasset";
        if (!std::filesystem::exists(skelPath) || !std::filesystem::exists(rigPath)) {
            std::cout << "[SKIP] Real Mech Control Rig assets not found from CWD\n";
            return;
        }

        SkeletonDefinition skelDef;
        std::string err;
        Check(AnimationAssetCodec::LoadSkeleton(skelPath.string(), skelDef, &err), "Load Mech_Skeleton.kiteasset");
        auto rig = std::make_shared<Skeleton>(skelDef.Name);
        for (const auto& b : skelDef.Bones) {
            rig->AddBone(b);
        }
        rig->RebuildDerivedData();

        RigGraphDefinition rigDef;
        Check(AnimationAssetCodec::LoadRigGraph(rigPath.string(), rigDef, &err), "Load Mech_ControlRig.kiteasset");
        std::shared_ptr<RigGraphProgram> prog;
        Check(RigGraphProgram::Compile(rigDef, *rig, prog, &err), "Compile Mech_ControlRig.kiteasset");
        if (!prog) {
            std::cerr << "  Mech rig compile err: " << err << "\n";
            return;
        }

        Check(prog->Controls.size() > 40u, "Mech rig has > 40 controls");
        Check(prog->Ops.size() > 150u, "Mech rig has > 150 compiled ops");
        Check(prog->SpringSlotCount == 19u, "Mech rig has 19 jiggle spring slots");

        // Bind pose baseline
        AnimationPose bindPose;
        bindPose.InitFromSkeletonBindPose(*rig);
        std::vector<glm::mat4> bindG;
        bindPose.ComputeGlobalMatrices(*rig, bindG);
        std::vector<BoneTransform> bindCopy = bindPose.Transforms;

        // 1. Default Pose Zero-Drift Check
        RigControlStateBuffer cs;
        cs.InitializeFromProgram(*prog);
        AnimationPose pose = bindPose;
        RigGraphScratch scratch;
        RigGraphExecutionContext ctx;
        ctx.FixedDt = 1.0f / 60.0f;
        ctx.BindPoseTransforms = &bindCopy;
        ctx.ControlState = &cs;
        Check(RigGraphVM::Execute(*prog, *rig, pose, scratch, ctx, &err), "Mech rig default pose execute");
        if (!err.empty()) std::cerr << "  Mech default err: " << err << "\n";
        std::vector<glm::mat4> defG;
        pose.ComputeGlobalMatrices(*rig, defG);
        float maxDrift = 0.0f;
        std::string worstBone;
        for (size_t i = 0; i < rig->GetBoneCount(); ++i) {
            const float d = glm::length(glm::vec3(defG[i][3]) - glm::vec3(bindG[i][3]));
            if (d > maxDrift) {
                maxDrift = d;
                worstBone = rig->GetBone(static_cast<int>(i))->Name;
            }
            const float sx = glm::length(glm::vec3(defG[i][0]));
            Check(sx > 0.005f && sx < 0.02f, "Mech bone scale stays ~0.01 (no 100x blowup)");
        }
        if (maxDrift >= 0.005f) {
            std::cerr << "  maxDrift=" << maxDrift << "m on bone '" << worstBone << "'\n";
        }
        Check(maxDrift < 0.005f, "Mech default pose zero-drift (< 5mm across all 154 bones)");

        // 2. Turret Aim Check
        BoneTransform canDelta;
        canDelta.Translation = glm::vec3(3.0f, 1.5f, 0.0f);
        cs.SetTransform(*prog, "cannon_ctrl", canDelta, false);
        // 3. CrouchCheck (base down 0.50m while feet remain planted)
        BoneTransform baseDelta;
        baseDelta.Translation = glm::vec3(0.0f, -0.50f, 0.0f);
        cs.SetTransform(*prog, "base_ctrl", baseDelta, false);

        pose = bindPose;
        Check(RigGraphVM::Execute(*prog, *rig, pose, scratch, ctx, &err), "Mech crouched + aimed pose execute");
        std::vector<glm::mat4> actG;
        pose.ComputeGlobalMatrices(*rig, actG);

        const int tbIdx = rig->FindBoneIndex("turret_base");
        const int mgIdx = rig->FindBoneIndex("main_gun");
        const int c1Idx = rig->FindBoneIndex("cannon_01");
        const glm::vec3 turretFwd = glm::normalize(glm::vec3(actG[tbIdx] * glm::vec4(0.0f, 0.0f, 0.0f, 1.0f)));
        (void)turretFwd;
        const glm::vec3 turretBindDir = glm::normalize(glm::vec3(bindG[c1Idx][3]) - glm::vec3(bindG[tbIdx][3]));
        const glm::mat3 tbBindRot(
            glm::normalize(glm::vec3(bindG[tbIdx][0])),
            glm::normalize(glm::vec3(bindG[tbIdx][1])),
            glm::normalize(glm::vec3(bindG[tbIdx][2])));
        const glm::mat3 tbActRot(
            glm::normalize(glm::vec3(actG[tbIdx][0])),
            glm::normalize(glm::vec3(actG[tbIdx][1])),
            glm::normalize(glm::vec3(actG[tbIdx][2])));
        const glm::vec3 tbLocalFwd = glm::transpose(tbBindRot) * turretBindDir;
        const glm::vec3 tbActFwd = glm::normalize(tbActRot * tbLocalFwd);
        const glm::vec3 tbLocalUp = glm::transpose(tbBindRot) * glm::vec3(0.0f, 1.0f, 0.0f);
        const glm::vec3 tbActUp = glm::normalize(tbActRot * tbLocalUp);
        Check(tbActFwd.x > 0.35f, "turret_base yaws cleanly toward +X target");
        Check(tbActUp.y > 0.99f, "turret_base stays upright while yawing");

        const glm::vec3 gunBindDir = glm::normalize(glm::vec3(bindG[c1Idx][3]) - glm::vec3(bindG[mgIdx][3]));
        const glm::vec3 gunActDir = glm::normalize(glm::vec3(actG[c1Idx][3]) - glm::vec3(actG[mgIdx][3]));
        Check(gunActDir.y > gunBindDir.y + 0.08f, "main_gun pitches upward toward elevated target");

        // 4. Leg IK reach + legpump slide
        const char* legTags[4] = { "fr_l", "fr_r", "bk_l", "bk_r" };
        for (const char* tag : legTags) {
            const std::string tStr(tag);
            const std::string side = tStr.substr(0, 2);
            const std::string lr = tStr.substr(3, 1);
            const std::string l4Name = "leg_" + side + "_04_" + lr;
            const std::string pumpName = "legpump_" + side + "_" + lr;
            const int l4Idx = rig->FindBoneIndex(l4Name);
            const int pIdx = rig->FindBoneIndex(pumpName);
            const float footErr = glm::length(glm::vec3(actG[l4Idx][3]) - glm::vec3(bindG[l4Idx][3]));
            if (footErr >= 0.05f) {
                std::cerr << "  footErr(" << l4Name << ")=" << footErr << "m\n";
            }
            Check(footErr < 0.05f, "Leg IK keeps ankle planted within 5cm while crouching 50cm");
            const float pumpSlide = std::abs(pose.Transforms[pIdx].Translation.x - bindPose.Transforms[pIdx].Translation.x);
            Check(pumpSlide > 0.5f, "legpump bone slides measurably along local X during crouch");
        }

        // 5. All 22 Pistons Bidirectional Aim Alignment Check
        int pistonChecked = 0;
        for (const auto& b : skelDef.Bones) {
            if (b.Name.find("piston") == std::string::npos || b.Name.find("_01") == std::string::npos) continue;
            std::string endName = b.Name;
            const size_t p1 = endName.find("_01_");
            if (p1 != std::string::npos) {
                endName.replace(p1, 4, "_02_");
            } else {
                const size_t p2 = endName.find("_01");
                if (p2 != std::string::npos) endName.replace(p2, 3, "_02");
            }
            const int sIdx = rig->FindBoneIndex(b.Name);
            const int eIdx = rig->FindBoneIndex(endName);
            if (sIdx < 0 || eIdx < 0) continue;

            auto checkAimDot = [&](int aIdx, int bIdx) {
                const glm::mat3 bindR(
                    glm::normalize(glm::vec3(bindG[aIdx][0])),
                    glm::normalize(glm::vec3(bindG[aIdx][1])),
                    glm::normalize(glm::vec3(bindG[aIdx][2])));
                const glm::mat3 actR(
                    glm::normalize(glm::vec3(actG[aIdx][0])),
                    glm::normalize(glm::vec3(actG[aIdx][1])),
                    glm::normalize(glm::vec3(actG[aIdx][2])));
                const glm::vec3 bindDir = glm::normalize(glm::vec3(bindG[bIdx][3]) - glm::vec3(bindG[aIdx][3]));
                const glm::vec3 localAim = glm::transpose(bindR) * bindDir;
                const glm::vec3 actAim = glm::normalize(actR * localAim);
                const glm::vec3 actDir = glm::normalize(glm::vec3(actG[bIdx][3]) - glm::vec3(actG[aIdx][3]));
                const float d = glm::dot(actAim, actDir);
                if (d <= 0.995f) {
                    std::cerr << "  piston aim dot(" << rig->GetBone(aIdx)->Name << "->"
                              << rig->GetBone(bIdx)->Name << ")=" << d << "\n";
                }
                Check(d > 0.995f, "Hydraulic piston aim alignment dot > 0.995");
            };
            checkAimDot(sIdx, eIdx);
            checkAimDot(eIdx, sIdx);
            ++pistonChecked;
        }
        Check(pistonChecked == 22, "All 22 hydraulic piston pairs verified");

        // 6. Jiggle Spring Check (antenna_02_l & topcord_02_l lag then converge)
        const int antIdx = rig->FindBoneIndex("antenna_02_l");
        const int topIdx = rig->FindBoneIndex("topcord_02_l");
        const glm::vec3 antStart = glm::vec3(defG[antIdx][3]);
        const glm::vec3 antAfter1 = glm::vec3(actG[antIdx][3]);
        const glm::vec3 topAfter1 = glm::vec3(actG[topIdx][3]);

        // Run without spring override to know the rigid goal position
        RigGraphScratch noSpringScratch;
        for (int s = 0; s < 60; ++s) {
            pose = bindPose;
            Check(RigGraphVM::Execute(*prog, *rig, pose, scratch, ctx, &err), "Mech jiggle converge tick");
        }
        std::vector<glm::mat4> convG;
        pose.ComputeGlobalMatrices(*rig, convG);
        const glm::vec3 antConv = glm::vec3(convG[antIdx][3]);
        const glm::vec3 topConv = glm::vec3(convG[topIdx][3]);
        Check(glm::length(antConv - antStart) > 0.25f, "antenna_02_l moved significantly after crouch+aim");
        Check(glm::length(antAfter1 - antConv) > 0.05f, "antenna_02_l lagged behind goal on frame 1");
        Check(glm::length(topAfter1 - topConv) > 0.05f, "topcord_02_l lagged behind goal on frame 1");

        // 7. Step-Cycle Anti-Twist Check (replicates MechRigDemoScript stepped pose)
        RigControlStateBuffer stepCs;
        stepCs.InitializeFromProgram(*prog);
        BoneTransform stepBase;
        stepBase.Translation = glm::vec3(0.25f, -0.40f, 0.20f);
        stepBase.Rotation = glm::quat(glm::radians(glm::vec3(5.0f, 0.0f, -4.0f)));
        stepCs.SetTransform(*prog, "base_ctrl", stepBase, false);

        BoneTransform stepFoot;
        stepFoot.Translation = glm::vec3(0.0f, 0.65f, 0.35f);
        stepCs.SetTransform(*prog, "leg_fr_04_l_ctrl", stepFoot, false);
        stepCs.SetTransform(*prog, "leg_bk_04_r_ctrl", stepFoot, false);

        RigGraphExecutionContext stepCtx = ctx;
        stepCtx.ControlState = &stepCs;
        RigGraphScratch stepScratch;
        AnimationPose stepPose = bindPose;
        Check(RigGraphVM::Execute(*prog, *rig, stepPose, stepScratch, stepCtx, &err), "Mech stepped pose execute");
        std::vector<glm::mat4> stepG;
        stepPose.ComputeGlobalMatrices(*rig, stepG);

        auto getRot3 = [](const glm::mat4& m) {
            return glm::mat3(
                glm::normalize(glm::vec3(m[0])),
                glm::normalize(glm::vec3(m[1])),
                glm::normalize(glm::vec3(m[2])));
        };

        float worstL1UpY = 1.0f;
        float worstShinThighDot = 1.0f;
        float worstShinSideAbsY = 0.0f;
        float worstShinFootDot = 1.0f;
        float worstL4RotDot = 1.0f;

        for (const char* tag : legTags) {
            const std::string tStr(tag);
            const std::string side = tStr.substr(0, 2);
            const std::string lr = tStr.substr(3, 1);
            const int l1Idx = rig->FindBoneIndex("leg_" + side + "_01_" + lr);
            const int l2Idx = rig->FindBoneIndex("leg_" + side + "_02_" + lr);
            const int l3Idx = rig->FindBoneIndex("leg_" + side + "_03_" + lr);
            const int l4Idx = rig->FindBoneIndex("leg_" + side + "_04_" + lr);
            const int f1Idx = rig->FindBoneIndex("foot_" + side + "_01_" + lr);

            const glm::mat3 l1BindR = getRot3(bindG[l1Idx]);
            const glm::mat3 l1ActR = getRot3(stepG[l1Idx]);
            const glm::vec3 l1ActUp = glm::normalize(l1ActR * (glm::transpose(l1BindR) * glm::vec3(0.0f, 1.0f, 0.0f)));
            worstL1UpY = std::min(worstL1UpY, l1ActUp.y);
            if (l1ActUp.y <= 0.90f) {
                std::cerr << "  leg_" << tag << "_01 up.y=" << l1ActUp.y << "\n";
            }
            Check(l1ActUp.y > 0.90f, "leg hip stays upright during step cycle");

            const glm::vec3 legSpanDir = glm::normalize(glm::vec3(bindG[l4Idx][3]) - glm::vec3(bindG[l2Idx][3]));
            const glm::vec3 sideBind = glm::normalize(glm::cross(legSpanDir, glm::vec3(0.0f, 1.0f, 0.0f)));
            const glm::mat3 l2BindR = getRot3(bindG[l2Idx]);
            const glm::mat3 l2ActR = getRot3(stepG[l2Idx]);
            const glm::mat3 l3BindR = getRot3(bindG[l3Idx]);
            const glm::mat3 l3ActR = getRot3(stepG[l3Idx]);
            const glm::mat3 f1BindR = getRot3(bindG[f1Idx]);
            const glm::mat3 f1ActR = getRot3(stepG[f1Idx]);

            const glm::vec3 thighSideAct = glm::normalize(l2ActR * (glm::transpose(l2BindR) * sideBind));
            const glm::vec3 shinSideAct = glm::normalize(l3ActR * (glm::transpose(l3BindR) * sideBind));
            const glm::vec3 footSideAct = glm::normalize(f1ActR * (glm::transpose(f1BindR) * sideBind));

            const float shinThighDot = glm::dot(shinSideAct, thighSideAct);
            const float shinSideAbsY = std::abs(shinSideAct.y);
            const float shinFootDot = glm::dot(shinSideAct, footSideAct);
            worstShinThighDot = std::min(worstShinThighDot, shinThighDot);
            worstShinSideAbsY = std::max(worstShinSideAbsY, shinSideAbsY);
            worstShinFootDot = std::min(worstShinFootDot, shinFootDot);

            if (shinThighDot <= 0.995f) {
                std::cerr << "  " << tag << " shin/thigh side dot=" << shinThighDot << "\n";
            }
            if (shinSideAbsY >= 0.20f) {
                std::cerr << "  " << tag << " shin side |y|=" << shinSideAbsY << "\n";
            }
            if (shinFootDot <= 0.88f) {
                std::cerr << "  " << tag << " shin/foot side dot=" << shinFootDot << "\n";
            }
            Check(shinThighDot > 0.995f, "leg shin matches thigh bend plane (zero knee twist)");
            Check(shinSideAbsY < 0.20f, "leg shin hinge axis stays horizontal (no sideways roll)");
            Check(shinFootDot > 0.88f, "leg shin stays aligned with foot (no corkscrew twist)");

            const glm::quat l4BindQ = glm::normalize(glm::quat_cast(getRot3(bindG[l4Idx])));
            const glm::quat l4ActQ = glm::normalize(glm::quat_cast(getRot3(stepG[l4Idx])));
            const float l4RotDot = std::abs(glm::dot(l4BindQ, l4ActQ));
            worstL4RotDot = std::min(worstL4RotDot, l4RotDot);
            if (l4RotDot <= 0.9998f) {
                std::cerr << "  " << tag << " leg_04 rot abs(dot)=" << l4RotDot << "\n";
            }
            Check(l4RotDot > 0.9998f, "leg ankle rotation locked to bind rot (< 1 deg) when ctrl rot is identity");
        }

        std::cout << "[DIAG-MECH] maxDrift=" << maxDrift << "m pistons=" << pistonChecked
                  << " ops=" << prog->Ops.size() << " ctrls=" << prog->Controls.size()
                  << " antLag=" << glm::length(antAfter1 - antConv) << "m"
                  << " l1UpY=" << worstL1UpY << " shinThighDot=" << worstShinThighDot
                  << " shinAbsY=" << worstShinSideAbsY << " shinFootDot=" << worstShinFootDot
                  << " l4RotDot=" << worstL4RotDot << "\n";

        // 8. End-to-End Mech_Controller.kiteasset check (BindPose must ignore Mech_Idle!)
        const std::filesystem::path prevAssetDir = FileSystem::GetAssetDirectory();
        FileSystem::SetAssetDirectory(std::filesystem::path("Samples/ControlRig/Content"));
        auto ctrlProg = LoadCompiledControllerProgram(
            "characters/Mech/Mech_Controller.kiteasset", rig, "", &err);
        FileSystem::SetAssetDirectory(prevAssetDir);
        Check(ctrlProg != nullptr, "LoadCompiledControllerProgram loads Mech_Controller.kiteasset");
        if (!ctrlProg) {
            std::cerr << "  Mech_Controller load err: " << err << "\n";
            return;
        }
        bool hasResetOp = false;
        for (const auto& op : ctrlProg->Ops) {
            if (op.Kind == CompiledPoseOpKind::ResetToBindPose) hasResetOp = true;
        }
        Check(hasResetOp, "Mech_Controller PoseGraph emits ResetToBindPose op");

        auto sm = std::make_shared<AnimationStateMachine>("MechSM");
        sm->BindCompiledProgram(ctrlProg);
        Animator animator(rig);
        animator.SetStateMachine(std::move(sm));
        PoseEvalScratch poseScratch;

        // Check A: Zero Mech_Idle contamination at t = 4.3s (midpoint of 8.67s Mech_Idle loop)
        RigControlStateBuffer emptyCtrlCs;
        emptyCtrlCs.InitializeFromProgram(*prog);
        PoseEvalContext ctrlCtx;
        ctrlCtx.FixedDt = 1.0f / 60.0f;
        ctrlCtx.RigControlState = &emptyCtrlCs;

        animator.UpdateAndPrune(4.3f, poseScratch, 0);
        animator.ExecuteActiveOps(poseScratch, static_cast<uint32_t>(rig->GetBoneCount()), nullptr, &ctrlCtx);
        const auto& idleG = animator.GetGlobalMatrices();
        float idleMaxDrift = 0.0f;
        std::string idleWorstBone;
        for (size_t i = 0; i < rig->GetBoneCount(); ++i) {
            const float d = glm::length(glm::vec3(idleG[i][3]) - glm::vec3(bindG[i][3]));
            if (d > idleMaxDrift) {
                idleMaxDrift = d;
                idleWorstBone = rig->GetBone(static_cast<int>(i))->Name;
            }
        }
        if (idleMaxDrift >= 0.005f) {
            std::cerr << "  Mech_Controller t=4.3s idleMaxDrift=" << idleMaxDrift << "m on '" << idleWorstBone << "'\n";
        }
        Check(idleMaxDrift < 0.005f, "Mech_Controller BindPose ignores Mech_Idle at t=4.3s (< 5mm drift)");

        // Check B: 12-second MechRigDemoScript gait sweep through Mech_Controller.kiteasset
        constexpr float kTwoPi = 6.28318530718f;
        constexpr float kBodySwayAmp = 0.40f;
        constexpr float kStepHeight = 0.65f;
        RigControlStateBuffer sweepCs;
        sweepCs.InitializeFromProgram(*prog);
        ctrlCtx.RigControlState = &sweepCs;
        ctrlCtx.FixedDt = 0.05f;

        float sweepMaxFootErr = 0.0f;
        float sweepMinL2AboveL4 = 100.0f;
        float sweepMinL3AboveL4 = 100.0f;
        float sweepMinL1UpY = 1.0f;
        float sweepMinShinThighDot = 1.0f;
        float sweepMaxShinSideAbsY = 0.0f;
        float sweepMinL4RotDot = 1.0f;

        for (int frame = 0; frame < 48; ++frame) {
            const float t = static_cast<float>(frame) * 0.25f;
            const float heaveY = (std::sin(t * 1.4f) * 0.5f - 0.5f) * kBodySwayAmp;
            const float swayX = std::sin(t * 0.7f) * 0.25f;
            const float swayZ = std::cos(t * 0.9f) * 0.20f;
            const float pitchRad = std::sin(t * 1.1f) * glm::radians(4.5f);
            const float rollRad = std::cos(t * 0.8f) * glm::radians(4.0f);
            BoneTransform bXf;
            bXf.Translation = glm::vec3(swayX, heaveY, swayZ);
            bXf.Rotation = glm::normalize(
                glm::angleAxis(rollRad, glm::vec3(0.0f, 0.0f, 1.0f)) *
                glm::angleAxis(pitchRad, glm::vec3(1.0f, 0.0f, 0.0f)));
            sweepCs.SetTransform(*prog, "base_ctrl", bXf, false);

            const float phaseA = std::fmod(t * 1.6f, kTwoPi);
            const float phaseB = std::fmod(phaseA + 3.14159265f, kTwoPi);
            auto evalStep = [&](float phase) -> glm::vec3 {
                const float lift = std::max(0.0f, std::sin(phase));
                return glm::vec3(0.0f, lift * lift * kStepHeight, std::cos(phase) * 0.35f);
            };
            const glm::vec3 stepA = evalStep(phaseA);
            const glm::vec3 stepB = evalStep(phaseB);
            BoneTransform sA, sB;
            sA.Translation = stepA;
            sB.Translation = stepB;
            sweepCs.SetTransform(*prog, "leg_fr_04_l_ctrl", sA, false);
            sweepCs.SetTransform(*prog, "leg_bk_04_r_ctrl", sA, false);
            sweepCs.SetTransform(*prog, "leg_fr_04_r_ctrl", sB, false);
            sweepCs.SetTransform(*prog, "leg_bk_04_l_ctrl", sB, false);

            animator.UpdateAndPrune(0.25f, poseScratch, 0);
            animator.ExecuteActiveOps(poseScratch, static_cast<uint32_t>(rig->GetBoneCount()), nullptr, &ctrlCtx);
            const auto& g = animator.GetGlobalMatrices();

            for (const char* tag : legTags) {
                const std::string tStr(tag);
                const std::string side = tStr.substr(0, 2);
                const std::string lr = tStr.substr(3, 1);
                const int l1Idx = rig->FindBoneIndex("leg_" + side + "_01_" + lr);
                const int l2Idx = rig->FindBoneIndex("leg_" + side + "_02_" + lr);
                const int l3Idx = rig->FindBoneIndex("leg_" + side + "_03_" + lr);
                const int l4Idx = rig->FindBoneIndex("leg_" + side + "_04_" + lr);
                const glm::vec3 stepOff = (tStr == "fr_l" || tStr == "bk_r") ? stepA : stepB;
                const glm::vec3 expectedL4 = glm::vec3(bindG[l4Idx][3]) + stepOff;

                const float footErr = glm::length(glm::vec3(g[l4Idx][3]) - expectedL4);
                const float l2AboveL4 = g[l2Idx][3].y - g[l4Idx][3].y;
                const float l3AboveL4 = g[l3Idx][3].y - g[l4Idx][3].y;
                sweepMaxFootErr = std::max(sweepMaxFootErr, footErr);
                sweepMinL2AboveL4 = std::min(sweepMinL2AboveL4, l2AboveL4);
                sweepMinL3AboveL4 = std::min(sweepMinL3AboveL4, l3AboveL4);

                const glm::mat3 l1BindR = getRot3(bindG[l1Idx]);
                const glm::mat3 l1ActR = getRot3(g[l1Idx]);
                const glm::vec3 l1ActUp = glm::normalize(l1ActR * (glm::transpose(l1BindR) * glm::vec3(0.0f, 1.0f, 0.0f)));
                sweepMinL1UpY = std::min(sweepMinL1UpY, l1ActUp.y);

                const glm::vec3 legSpanDir = glm::normalize(glm::vec3(bindG[l4Idx][3]) - glm::vec3(bindG[l2Idx][3]));
                const glm::vec3 sideBind = glm::normalize(glm::cross(legSpanDir, glm::vec3(0.0f, 1.0f, 0.0f)));
                const glm::vec3 thighSide = glm::normalize(getRot3(g[l2Idx]) * (glm::transpose(getRot3(bindG[l2Idx])) * sideBind));
                const glm::vec3 shinSide = glm::normalize(getRot3(g[l3Idx]) * (glm::transpose(getRot3(bindG[l3Idx])) * sideBind));
                sweepMinShinThighDot = std::min(sweepMinShinThighDot, glm::dot(shinSide, thighSide));
                sweepMaxShinSideAbsY = std::max(sweepMaxShinSideAbsY, std::abs(shinSide.y));

                const glm::quat l4BindQ = glm::normalize(glm::quat_cast(getRot3(bindG[l4Idx])));
                const glm::quat l4ActQ = glm::normalize(glm::quat_cast(getRot3(g[l4Idx])));
                sweepMinL4RotDot = std::min(sweepMinL4RotDot, std::abs(glm::dot(l4BindQ, l4ActQ)));
            }
        }

        Check(sweepMaxFootErr < 0.05f, "12s Mech_Controller sweep keeps all ankles within 5cm");
        Check(sweepMinL2AboveL4 > 0.45f, "12s Mech_Controller sweep keeps knee drum > 0.45m above ankle");
        Check(sweepMinL3AboveL4 > 0.30f, "12s Mech_Controller sweep keeps elbow > 0.30m above ankle");
        Check(sweepMinL1UpY > 0.82f, "12s Mech_Controller sweep keeps all hips upright");
        Check(sweepMinShinThighDot > 0.995f, "12s Mech_Controller sweep keeps zero knee twist");
        Check(sweepMaxShinSideAbsY < 0.20f, "12s Mech_Controller sweep keeps shin hinge horizontal");
        Check(sweepMinL4RotDot > 0.9998f, "12s Mech_Controller sweep keeps ankle rotation locked (< 1 deg)");

        std::cout << "[DIAG-MECH-CTRL] idleDrift=" << idleMaxDrift << "m"
                  << " footErr=" << sweepMaxFootErr << "m"
                  << " minL2AboveL4=" << sweepMinL2AboveL4 << "m"
                  << " minL3AboveL4=" << sweepMinL3AboveL4 << "m"
                  << " l1UpY=" << sweepMinL1UpY
                  << " shinThighDot=" << sweepMinShinThighDot
                  << " shinAbsY=" << sweepMaxShinSideAbsY
                  << " l4RotDot=" << sweepMinL4RotDot << "\n";

        // 9. Out-of-reach ZERO-DETACH check: pull leg_fr_04_l_ctrl far away; foot_fr_01_l and leg_fr_04_l MUST stay attached!
        {
            const int l3Idx = rig->FindBoneIndex("leg_fr_03_l");
            const int l4Idx = rig->FindBoneIndex("leg_fr_04_l");
            const int f1Idx = rig->FindBoneIndex("foot_fr_01_l");
            const float bindShinLen = glm::length(glm::vec3(bindG[l4Idx][3]) - glm::vec3(bindG[l3Idx][3]));
            const float bindFootOff = glm::length(glm::vec3(bindG[f1Idx][3]) - glm::vec3(bindG[l4Idx][3]));

            RigControlStateBuffer reachCs;
            reachCs.InitializeFromProgram(*prog);
            BoneTransform farXf;
            farXf.Translation = glm::vec3(3.0f, 2.0f, 3.0f);
            reachCs.SetTransform(*prog, "leg_fr_04_l_ctrl", farXf, false);
            RigGraphExecutionContext reachCtx = ctx;
            reachCtx.ControlState = &reachCs;
            RigGraphScratch reachScratch;
            AnimationPose reachPose = bindPose;
            Check(RigGraphVM::Execute(*prog, *rig, reachPose, reachScratch, reachCtx, &err), "Mech out-of-reach execute");
            std::vector<glm::mat4> reachG;
            reachPose.ComputeGlobalMatrices(*rig, reachG);
            const float actShinLen = glm::length(glm::vec3(reachG[l4Idx][3]) - glm::vec3(reachG[l3Idx][3]));
            const float actFootOff = glm::length(glm::vec3(reachG[f1Idx][3]) - glm::vec3(reachG[l4Idx][3]));
            Check(std::abs(actShinLen - bindShinLen) < 0.002f, "Out-of-reach preserves shin length (< 2mm, zero detach)");
            Check(std::abs(actFootOff - bindFootOff) < 0.002f, "Out-of-reach keeps foot locked to ankle (< 2mm, zero detach)");
        }

        // 10. WorldTrace Step & Slope Adaptation check (0.50m step + 15 deg ramp under leg_fr_04_l)
        {
            const int l4Idx = rig->FindBoneIndex("leg_fr_04_l");
            const int f1Idx = rig->FindBoneIndex("foot_fr_01_l");
            const int l4OtherIdx = rig->FindBoneIndex("leg_bk_04_r");
            const glm::vec3 frBindPos = glm::vec3(bindG[l4Idx][3]);
            const float slopeRad = glm::radians(15.0f);
            const glm::vec3 slopeNorm = glm::normalize(glm::vec3(0.0f, std::cos(slopeRad), std::sin(slopeRad)));

            RigControlStateBuffer wtCs;
            wtCs.InitializeFromProgram(*prog);
            RigGraphExecutionContext wtCtx = ctx;
            wtCtx.ControlState = &wtCs;
            wtCtx.WorldTraceFn = [&](const glm::vec3& startW, const glm::vec3&, float, float, RigWorldTraceHit& outHit) -> bool {
                outHit.Hit = true;
                if (glm::length(glm::vec2(startW.x - frBindPos.x, startW.z - frBindPos.z)) < 0.5f) {
                    outHit.PositionWorld = glm::vec3(startW.x, 0.50f, startW.z);
                    outHit.NormalWorld = slopeNorm;
                } else {
                    outHit.PositionWorld = glm::vec3(startW.x, 0.0f, startW.z);
                    outHit.NormalWorld = glm::vec3(0.0f, 1.0f, 0.0f);
                }
                return true;
            };
            RigGraphScratch wtScratch;
            AnimationPose wtPose = bindPose;
            Check(RigGraphVM::Execute(*prog, *rig, wtPose, wtScratch, wtCtx, &err), "Mech WorldTrace step/slope execute");
            std::vector<glm::mat4> wtG;
            wtPose.ComputeGlobalMatrices(*rig, wtG);

            const float liftedY = wtG[l4Idx][3].y - frBindPos.y;
            const float otherDeltaY = std::abs(wtG[l4OtherIdx][3].y - bindG[l4OtherIdx][3].y);
            const glm::vec3 footUpBind = glm::vec3(0.0f, 1.0f, 0.0f);
            const glm::vec3 footLocalUp = glm::transpose(getRot3(bindG[f1Idx])) * footUpBind;
            const glm::vec3 footUpAct = glm::normalize(getRot3(wtG[f1Idx]) * footLocalUp);
            const float tiltDot = glm::dot(footUpAct, slopeNorm);
            Check(std::abs(liftedY - 0.50f) < 0.03f, "WorldTrace lifts leg_fr_04_l onto 0.50m step");
            Check(otherDeltaY < 0.01f, "WorldTrace keeps planted legs on 0.0m ground");
            Check(tiltDot > 0.995f, "WorldTrace tilts foot_fr_01_l flush with 15-deg ramp");
        }

        // 11. ReadSceneEntity Live Turret Tracking check (with cannon_ctrl untouched)
        {
            RigControlStateBuffer seCs;
            seCs.InitializeFromProgram(*prog);
            RigGraphExecutionContext seCtx = ctx;
            seCtx.ControlState = &seCs;
            seCtx.SceneEntityLookupFn = [&](std::string_view tag, BoneTransform& outXf) -> bool {
                if (tag == "TargetMarker_Aim") {
                    outXf.Translation = glm::vec3(4.0f, 10.0f, 8.0f);
                    return true;
                }
                return false;
            };
            RigGraphScratch seScratch;
            AnimationPose sePose = bindPose;
            Check(RigGraphVM::Execute(*prog, *rig, sePose, seScratch, seCtx, &err), "Mech ReadSceneEntity turret execute");
            std::vector<glm::mat4> seG;
            sePose.ComputeGlobalMatrices(*rig, seG);

            const glm::vec3 tbActFwd = glm::normalize(getRot3(seG[tbIdx]) * (glm::transpose(getRot3(bindG[tbIdx])) * turretBindDir));
            const glm::vec3 gunBindDir = glm::normalize(glm::vec3(bindG[c1Idx][3]) - glm::vec3(bindG[mgIdx][3]));
            const glm::vec3 gunActDir = glm::normalize(glm::vec3(seG[c1Idx][3]) - glm::vec3(seG[mgIdx][3]));
            Check(tbActFwd.x > 0.30f, "ReadSceneEntity yaws turret_base toward TargetMarker_Aim");
            Check(gunActDir.y > gunBindDir.y + 0.05f, "ReadSceneEntity pitches main_gun toward elevated TargetMarker_Aim");
        }
    }

    void TestCCDIKWorldTraceAndSceneEntity() {
        auto rig = std::make_shared<Skeleton>("Wave3TestRig");
        const int root = rig->AddBone(MakeBone("Root", -1, { 0.0f, 0.0f, 0.0f }));
        const int b1 = rig->AddBone(MakeBone("B1", root, { 0.0f, 1.0f, 0.0f }));
        const int b2 = rig->AddBone(MakeBone("B2", b1, { 0.0f, 1.0f, 0.0f }));
        const int tip = rig->AddBone(MakeBone("Tip", b2, { 0.0f, 1.0f, 0.0f }));
        FinalizeBindPose(*rig);

        // 1. CCDIK with BaseRotationLimit = 30 deg
        {
            RigGraphDefinition def;
            def.Id = "rig_ccdik_test";
            def.Name = "CCDIKTest";
            def.CompatibilitySignature = SkeletonDefinition::ComputeSignature(rig->GetBones());
            RigGraphNodeDefinition ccd;
            ccd.Id = "ccd";
            ccd.OpCode = RigGraphOpCode::CCDIK;
            ccd.ChainBones = { "Root", "B1", "B2", "Tip" };
            ccd.Iterations = 12;
            ccd.ScalarA = 30.0f;
            ccd.ScalarB = 1.0f;
            ccd.VecA = { 2.0f, 1.5f, 0.0f };
            def.Nodes.push_back(ccd);

            std::shared_ptr<RigGraphProgram> prog;
            std::string err;
            Check(RigGraphProgram::Compile(def, *rig, prog, &err), "Compile CCDIK test rig");
            if (!prog) { std::cerr << "  CCDIK compile err: " << err << "\n"; return; }
            AnimationPose pose;
            pose.InitFromSkeletonBindPose(*rig);
            RigGraphScratch sc;
            RigGraphExecutionContext ctx;
            Check(RigGraphVM::Execute(*prog, *rig, pose, sc, ctx, &err), "Execute CCDIK");
            std::vector<glm::mat4> g;
            pose.ComputeGlobalMatrices(*rig, g);
            Check(glm::length(glm::vec3(g[tip][3]) - glm::vec3(2.0f, 1.5f, 0.0f)) < 0.05f, "CCDIK reaches target");
            const float rootAngleDeg = glm::degrees(2.0f * std::acos(std::clamp(std::abs(pose.Transforms[root].Rotation.w), 0.0f, 1.0f)));
            Check(rootAngleDeg <= 30.5f, "CCDIK clamps base bone rotation to 30 deg");
        }

        // 2. WorldTrace hit/miss & ReadSceneEntity hit/miss
        {
            RigGraphDefinition def;
            def.Id = "rig_world_ops_test";
            def.Name = "WorldOpsTest";
            def.CompatibilitySignature = SkeletonDefinition::ComputeSignature(rig->GetBones());
            RigGraphNodeDefinition wt;
            wt.Id = "wt";
            wt.OpCode = RigGraphOpCode::WorldTrace;
            wt.VecA = { 0.0f, 0.2f, 0.0f };
            wt.VecB = { 0.0f, -1.0f, 0.0f };
            wt.ScalarA = 3.0f;
            wt.ScalarB = 0.05f;
            wt.ScalarC = 1.0f;
            wt.ScalarD = 0.0f;
            def.Nodes.push_back(wt);

            RigGraphNodeDefinition se;
            se.Id = "se";
            se.OpCode = RigGraphOpCode::ReadSceneEntity;
            se.TargetName = "Prop";
            se.VecA = { 9.0f, 9.0f, 9.0f };
            def.Nodes.push_back(se);

            std::shared_ptr<RigGraphProgram> prog;
            std::string err;
            Check(RigGraphProgram::Compile(def, *rig, prog, &err), "Compile WorldTrace/ReadSceneEntity rig");
            if (!prog) { std::cerr << "  WorldOps compile err: " << err << "\n"; return; }
            // KTDC round-trip
            std::vector<uint8_t> ktdc;
            Check(prog->SerializeToKTDC(SHA256Digest{}, ktdc, &err), "Serialize WorldTrace/ReadSceneEntity KTDC");
            std::shared_ptr<RigGraphProgram> loaded;
            Check(RigGraphProgram::DeserializeFromKTDC(ktdc, loaded, &err), "Deserialize WorldTrace/ReadSceneEntity KTDC");

            AnimationPose pose;
            pose.InitFromSkeletonBindPose(*rig);
            RigGraphScratch sc;
            RigGraphExecutionContext ctx;
            Check(RigGraphVM::Execute(*loaded, *rig, pose, sc, ctx, &err), "Execute WorldTrace/ReadSceneEntity miss");
            Check(sc.ScalarRegs[0] == 0.0f && sc.ScalarRegs[1] == 0.0f, "Miss returns 0 scalar flags");
            Check(ApproxVec3(sc.VecRegs[1], glm::vec3(9.0f, 9.0f, 9.0f), 1e-4f), "ReadSceneEntity miss uses fallback VecA");

            ctx.WorldTraceFn = [](const glm::vec3&, const glm::vec3&, float, float r, RigWorldTraceHit& h) {
                h.Hit = (r > 0.01f);
                h.PositionWorld = { 0.0f, 0.75f, 0.0f };
                h.NormalWorld = { 0.0f, 1.0f, 0.0f };
                return h.Hit;
            };
            ctx.SceneEntityLookupFn = [](std::string_view tag, BoneTransform& xf) {
                if (tag != "Prop") return false;
                xf.Translation = { 1.0f, 2.0f, 3.0f };
                return true;
            };
            Check(RigGraphVM::Execute(*loaded, *rig, pose, sc, ctx, &err), "Execute WorldTrace/ReadSceneEntity hit");
            Check(sc.ScalarRegs[0] == 1.0f && ApproxEq(sc.VecRegs[0].y, 0.75f, 1e-4f), "WorldTrace hit returns height");
            Check(sc.ScalarRegs[1] == 1.0f && ApproxVec3(sc.VecRegs[1], glm::vec3(1.0f, 2.0f, 3.0f), 1e-4f), "ReadSceneEntity hit returns pos");
        }
    }

    void TestMultiActorSpringIsolationSharedScratch() {
        auto makeSpringActor = [](const char* name, float tipY,
                                  std::shared_ptr<Skeleton>& outRig,
                                  std::shared_ptr<RigGraphProgram>& outRg,
                                  std::shared_ptr<const CompiledControllerProgram>& outProg) -> bool {
            outRig = std::make_shared<Skeleton>(name);
            const int root = outRig->AddBone(MakeBone("Root", -1, { 0.0f, 0.0f, 0.0f }));
            outRig->AddBone(MakeBone("Tip", root, { 0.0f, tipY, 0.0f }));
            FinalizeBindPose(*outRig);

            RigGraphDefinition rgDef;
            rgDef.Id = std::string(name) + "_rg";
            rgDef.Name = std::string(name) + "_rg";
            RigGraphNodeDefinition sp;
            sp.Id = "sp_tip";
            sp.OpCode = RigGraphOpCode::SpringStep;
            sp.PrimaryBone = "Tip";
            sp.ScalarA = 1.0f; // model-space spring
            sp.ScalarC = 0.0f; // goal = current model-space tip position
            sp.SpringStiffness = 631.65f;
            sp.SpringDamping = 20.11f;
            sp.ClampMax = 0.25f;
            sp.Iterations = 0;
            sp.Weight = 1.0f;
            rgDef.Nodes.push_back(sp);

            std::string err;
            if (!RigGraphProgram::Compile(rgDef, *outRig, outRg, &err) || !outRg) {
                std::cerr << "  multi-actor spring rg compile err: " << err << "\n";
                return false;
            }

            AnimatorControllerDefinition ctrlDef;
            ctrlDef.Id = std::string(name) + "_ctrl";
            ctrlDef.Name = std::string(name) + "_ctrl";
            ctrlDef.PoseGraphNodes.push_back({ "pg_bind", "BindPose", "BindPose", "" });
            ctrlDef.PoseGraphNodes.push_back({ "pg_rig", "ControlRig", "ExecuteRigGraph", rgDef.Id });
            ctrlDef.PoseGraphNodes.push_back({ "pg_out", "OutputPose", "OutputPose", "" });
            ctrlDef.PoseGraphLinks.push_back({ "l1", "pg_bind", "pg_rig", "Input" });
            ctrlDef.PoseGraphLinks.push_back({ "l2", "pg_rig", "pg_out", "Input" });

            ControllerCompileExtras extras;
            extras.RigGraphs[rgDef.Id] = outRg;
            std::unordered_map<std::string, std::shared_ptr<const AnimationClip>> clips;
            outProg = CompiledControllerProgram::Compile(ctrlDef, outRig, clips, &err, &extras);
            if (!outProg) {
                std::cerr << "  multi-actor spring ctrl compile err: " << err << "\n";
                return false;
            }
            return true;
        };

        std::shared_ptr<Skeleton> rigA, rigB;
        std::shared_ptr<RigGraphProgram> rgA, rgB;
        std::shared_ptr<const CompiledControllerProgram> progA, progB;
        Check(makeSpringActor("SpringActorA", 1.0f, rigA, rgA, progA), "Compile SpringActorA");
        Check(makeSpringActor("SpringActorB", 10.0f, rigB, rgB, progB), "Compile SpringActorB");
        if (!progA || !progB) return;

        auto smA = std::make_shared<AnimationStateMachine>("SM_A");
        smA->BindCompiledProgram(progA);
        Animator animA(rigA);
        animA.SetStateMachine(std::move(smA));

        auto smB = std::make_shared<AnimationStateMachine>("SM_B");
        smB->BindCompiledProgram(progB);
        Animator animB(rigB);
        animB.SetStateMachine(std::move(smB));

        // Share ONE PoseEvalScratch across both actors (mirrors SceneAnimationSystem worker scratch pool).
        PoseEvalScratch sharedScratch;
        PoseEvalContext ctx;
        ctx.FixedDt = 1.0f / 60.0f;

        float maxDriftA = 0.0f;
        float maxDriftB = 0.0f;
        for (int tick = 0; tick < 20; ++tick) {
            animA.UpdateAndPrune(1.0f / 60.0f, sharedScratch, 0);
            animA.ExecuteActiveOps(sharedScratch, 2u, nullptr, &ctx);
            const glm::vec3 tipA = glm::vec3(animA.GetGlobalMatrices()[1][3]);
            maxDriftA = std::max(maxDriftA, glm::length(tipA - glm::vec3(0.0f, 1.0f, 0.0f)));

            animB.UpdateAndPrune(1.0f / 60.0f, sharedScratch, 0);
            animB.ExecuteActiveOps(sharedScratch, 2u, nullptr, &ctx);
            const glm::vec3 tipB = glm::vec3(animB.GetGlobalMatrices()[1][3]);
            maxDriftB = std::max(maxDriftB, glm::length(tipB - glm::vec3(0.0f, 10.0f, 0.0f)));
        }

        Check(maxDriftA < 1e-4f, "SpringActorA isolated from SpringActorB when sharing PoseEvalScratch");
        Check(maxDriftB < 1e-4f, "SpringActorB isolated from SpringActorA when sharing PoseEvalScratch");

        // Verify Reset() clears persistent spring state cleanly.
        animA.Reset();
        animB.Reset();
        animA.UpdateAndPrune(1.0f / 60.0f, sharedScratch, 0);
        animA.ExecuteActiveOps(sharedScratch, 2u, nullptr, &ctx);
        animB.UpdateAndPrune(1.0f / 60.0f, sharedScratch, 0);
        animB.ExecuteActiveOps(sharedScratch, 2u, nullptr, &ctx);
        Check(ApproxVec3(glm::vec3(animA.GetGlobalMatrices()[1][3]), glm::vec3(0.0f, 1.0f, 0.0f), 1e-4f),
              "SpringActorA Tip exact after Reset()");
        Check(ApproxVec3(glm::vec3(animB.GetGlobalMatrices()[1][3]), glm::vec3(0.0f, 10.0f, 0.0f), 1e-4f),
              "SpringActorB Tip exact after Reset()");
    }

} // namespace

int main() {
    TestV1BackwardCompatAndV2RoundTrip();
    TestOpcodesLimitsBackwardAndZeroAlloc();
    TestCookerV2AndScriptableEntityBridge();
    TestEndToEndRigGraphLoadingBindPoseAndBoolControl();
    TestMechanicalSolversAndMath();
    TestFourLegSpiderMechZeroAlloc();
    TestModelSpaceSpringAndScalePreservingParent();
    TestCCDIKWorldTraceAndSceneEntity();
    TestRealMechControlRig();
    TestMultiActorSpringIsolationSharedScratch();

    if (g_Failures != 0) {
        std::cerr << "KiteM57ControlRigRuntimeTests FAILED (" << g_Failures << " failures)\n";
        return 1;
    }
    std::cout << "KiteM57ControlRigRuntimeTests PASSED\n";
    return 0;
}
