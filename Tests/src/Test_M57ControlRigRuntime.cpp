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
#include <Kite/AnimationStateMachine.hpp>
#include <Kite/CompiledControllerProgram.hpp>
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

} // namespace

int main() {
    TestV1BackwardCompatAndV2RoundTrip();
    TestOpcodesLimitsBackwardAndZeroAlloc();
    TestCookerV2AndScriptableEntityBridge();

    if (g_Failures != 0) {
        std::cerr << "KiteM57ControlRigRuntimeTests FAILED (" << g_Failures << " failures)\n";
        return 1;
    }
    std::cout << "KiteM57ControlRigRuntimeTests PASSED\n";
    return 0;
}
