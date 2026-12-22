#include <Kite/AnimationAssetCodec.hpp>
#include <Kite/AnimationStudioPanel.hpp>
#include <Kite/CompiledControllerProgram.hpp>
#include <Kite/Skeleton.hpp>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <string>
#include <unordered_map>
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

    std::shared_ptr<Skeleton> BuildTestRig() {
        auto rig = std::make_shared<Skeleton>("M59TestRig");
        const int root = rig->AddBone(MakeBone("Root", -1, { 0.0f, 0.0f, 0.0f }));
        const int pelvis = rig->AddBone(MakeBone("Pelvis", root, { 0.0f, 1.0f, 0.0f }));
        rig->AddBone(MakeBone("Spine", pelvis, { 0.0f, 0.35f, 0.0f }));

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

    std::shared_ptr<const AnimationClip> MakeDummyClip(const std::string& name) {
        return std::make_shared<AnimationClip>(name, 1.0f, 30.0f);
    }

    std::unordered_map<std::string, std::shared_ptr<const AnimationClip>> MakeClipMap(
        const AnimatorControllerDefinition& def) {
        std::unordered_map<std::string, std::shared_ptr<const AnimationClip>> map;
        for (const auto& s : def.States) {
            if (!s.MotionAssetRef.empty()) {
                map[s.MotionAssetRef] = MakeDummyClip(s.MotionAssetRef);
            }
        }
        return map;
    }

    ParameterDefinition MakeBoolParam(const char* id, const char* name, bool defVal = false) {
        ParameterDefinition p;
        p.Id = id;
        p.Name = name;
        p.Type = AnimatorParameterType::Bool;
        p.Default = defVal;
        return p;
    }

    ParameterDefinition MakeFloatParam(const char* id, const char* name, float defVal = 0.0f) {
        ParameterDefinition p;
        p.Id = id;
        p.Name = name;
        p.Type = AnimatorParameterType::Float;
        p.Default = defVal;
        return p;
    }

    StateDefinition MakeClipState(const char* id, const char* name, const char* clipRef, glm::vec2 pos = {}) {
        StateDefinition s;
        s.Id = id;
        s.Name = name;
        s.NodeType = AnimationNodeType::Clip;
        s.MotionAssetRef = clipRef;
        s.Loop = true;
        s.GraphPosition = pos;
        return s;
    }

    ConditionGroupDefinition MakeBoolTrueGroup(const char* paramId) {
        ConditionDefinition c;
        c.Parameter = paramId;
        c.Operator = ConditionOperator::IsTrue;
        c.Operand = true;
        ConditionGroupDefinition g;
        g.Conditions.push_back(c);
        return g;
    }

    ConditionGroupDefinition MakeFloatGreaterGroup(const char* paramId, float value) {
        ConditionDefinition c;
        c.Parameter = paramId;
        c.Operator = ConditionOperator::Greater;
        c.Operand = value;
        ConditionGroupDefinition g;
        g.Conditions.push_back(c);
        return g;
    }

    void TestStateAliasCodecAndFlattening() {
        std::cout << "[Test] TestStateAliasCodecAndFlattening\n";
        auto rig = BuildTestRig();

        AnimatorControllerDefinition def;
        def.Id = "ctrl_alias";
        def.Name = "AliasController";
        def.CompatibilitySignature = SkeletonDefinition::ComputeSignature(rig->GetBones());
        def.Parameters.push_back(MakeBoolParam("p_grounded", "IsGrounded", true));
        def.States.push_back(MakeClipState("st_idle", "Idle", "idle.kiteasset", { 0.0f, 0.0f }));
        def.States.push_back(MakeClipState("st_walk", "Walk", "walk.kiteasset", { 220.0f, 0.0f }));
        def.States.push_back(MakeClipState("st_fall", "Fall", "fall.kiteasset", { 440.0f, 0.0f }));
        def.EntryStateId = "st_idle";

        StateAliasDefinition alias;
        alias.Id = "alias_grounded";
        alias.Name = "GroundedAlias";
        alias.MemberStateIds = { "st_idle", "st_walk" };
        alias.GraphPosition = { 120.0f, -140.0f };
        def.StateAliases.push_back(alias);

        TransitionDefinition tr;
        tr.Id = "tr_alias_fall";
        tr.FromState = "alias_grounded";
        tr.ToState = "st_fall";
        tr.CrossfadeSeconds = 0.12f;
        tr.BlendMode = TransitionBlendMode::Inertialize;
        ConditionDefinition c;
        c.Parameter = "p_grounded";
        c.Operator = ConditionOperator::IsFalse;
        c.Operand = false;
        ConditionGroupDefinition grp;
        grp.Conditions.push_back(c);
        tr.ConditionGroups.push_back(grp);
        def.Transitions.push_back(tr);

        std::vector<std::string> errs;
        Check(def.Validate(&errs), "StateAlias controller should validate");
        if (!errs.empty()) {
            for (const auto& e : errs) std::cerr << "  validate err: " << e << "\n";
        }

        // Round-trip via codec
        const std::filesystem::path tmpPath = std::filesystem::temp_directory_path() / "kite_m59_alias_test.kiteasset";
        std::string ioErr;
        Check(AnimationAssetCodec::SaveAnimatorController(tmpPath.string(), def, &ioErr), "Save StateAlias controller failed");

        AnimatorControllerDefinition loaded;
        Check(AnimationAssetCodec::LoadAnimatorController(tmpPath.string(), loaded, &ioErr), "Load StateAlias controller failed");
        std::error_code ec;
        std::filesystem::remove(tmpPath, ec);

        Check(loaded.StateAliases.size() == 1, "Loaded StateAliases count mismatch");
        if (loaded.StateAliases.size() == 1) {
            Check(loaded.StateAliases[0].Id == "alias_grounded", "Loaded alias Id mismatch");
            Check(loaded.StateAliases[0].Name == "GroundedAlias", "Loaded alias Name mismatch");
            Check(loaded.StateAliases[0].MemberStateIds.size() == 2, "Loaded alias MemberStateIds count mismatch");
        }

        // Compile and verify fan-out provenance
        std::string diag;
        auto prog = CompiledControllerProgram::Compile(loaded, rig, MakeClipMap(loaded), &diag);
        Check(prog != nullptr, "StateAlias controller compile should succeed");
        if (prog) {
            size_t aliasExpanded = 0;
            bool sawFromIdle = false;
            bool sawFromWalk = false;
            const int32_t idleIdx = prog->FindStateIndex("st_idle");
            const int32_t walkIdx = prog->FindStateIndex("st_walk");
            const int32_t fallIdx = prog->FindStateIndex("st_fall");
            for (const auto& ct : prog->Transitions) {
                if (ct.SourceAliasId == "alias_grounded" && ct.SourceTransitionId == "tr_alias_fall") {
                    ++aliasExpanded;
                    if (ct.FromStateIndex == idleIdx && ct.ToStateIndex == fallIdx) sawFromIdle = true;
                    if (ct.FromStateIndex == walkIdx && ct.ToStateIndex == fallIdx) sawFromWalk = true;
                }
            }
            Check(aliasExpanded == 2, "StateAlias should expand to 2 direct compiled transitions");
            Check(sawFromIdle && sawFromWalk, "Expanded alias transitions must originate from Idle and Walk");
        }
    }

    void TestConduitContractionAndCycleRejection() {
        std::cout << "[Test] TestConduitContractionAndCycleRejection\n";
        auto rig = BuildTestRig();

        AnimatorControllerDefinition def;
        def.Id = "ctrl_conduit";
        def.Name = "ConduitController";
        def.CompatibilitySignature = SkeletonDefinition::ComputeSignature(rig->GetBones());
        def.Parameters.push_back(MakeBoolParam("p_can_act", "CanAct", true));
        def.Parameters.push_back(MakeFloatParam("p_speed", "Speed", 0.0f));
        def.States.push_back(MakeClipState("st_idle", "Idle", "idle.kiteasset", { 0.0f, 0.0f }));
        def.States.push_back(MakeClipState("st_sprint", "Sprint", "sprint.kiteasset", { 420.0f, 0.0f }));
        def.EntryStateId = "st_idle";

        ConduitDefinition conduit;
        conduit.Id = "cond_move_gate";
        conduit.Name = "MoveGate";
        conduit.ConditionGroups.push_back(MakeBoolTrueGroup("p_can_act"));
        def.Conduits.push_back(conduit);

        TransitionDefinition tIn;
        tIn.Id = "tr_in";
        tIn.FromState = "st_idle";
        tIn.ToState = "cond_move_gate";
        def.Transitions.push_back(tIn);

        TransitionDefinition tOut;
        tOut.Id = "tr_out";
        tOut.FromState = "cond_move_gate";
        tOut.ToState = "st_sprint";
        tOut.CrossfadeSeconds = 0.15f;
        tOut.ConditionGroups.push_back(MakeFloatGreaterGroup("p_speed", 2.0f));
        def.Transitions.push_back(tOut);

        std::vector<std::string> errs;
        Check(def.Validate(&errs), "Conduit controller should validate");

        // Save & reload round-trip
        const std::filesystem::path tmpPath = std::filesystem::temp_directory_path() / "kite_m59_conduit_test.kiteasset";
        std::string ioErr;
        Check(AnimationAssetCodec::SaveAnimatorController(tmpPath.string(), def, &ioErr), "Save Conduit controller failed");
        AnimatorControllerDefinition loaded;
        Check(AnimationAssetCodec::LoadAnimatorController(tmpPath.string(), loaded, &ioErr), "Load Conduit controller failed");
        std::error_code ec;
        std::filesystem::remove(tmpPath, ec);
        Check(loaded.Conduits.size() == 1 && loaded.Conduits[0].ConditionGroups.size() == 1, "Loaded Conduit gate mismatch");

        std::string diag;
        auto prog = CompiledControllerProgram::Compile(loaded, rig, MakeClipMap(loaded), &diag);
        Check(prog != nullptr, "Conduit controller compile should succeed");
        if (prog) {
            const int32_t idleIdx = prog->FindStateIndex("st_idle");
            const int32_t sprintIdx = prog->FindStateIndex("st_sprint");
            bool foundContracted = false;
            for (const auto& ct : prog->Transitions) {
                if (ct.FromStateIndex == idleIdx && ct.ToStateIndex == sprintIdx) {
                    const bool hasConduitProv = std::find(ct.SourceConduitIds.begin(), ct.SourceConduitIds.end(), "cond_move_gate") != ct.SourceConduitIds.end();
                    Check(hasConduitProv, "Contracted transition should preserve SourceConduitIds provenance");
                    Check(ct.ConditionGroups.size() == 1 && ct.ConditionGroups[0].size() == 2,
                          "Contracted conduit transition should AND-merge gate and outgoing conditions");
                    foundContracted = true;
                }
            }
            Check(foundContracted, "Conduit must contract into direct Idle -> Sprint transition");
        }

        // Conduit cycle rejection
        AnimatorControllerDefinition cycleDef = def;
        ConduitDefinition c2;
        c2.Id = "cond_b";
        c2.Name = "ConduitB";
        cycleDef.Conduits.push_back(c2);
        TransitionDefinition cyc1;
        cyc1.Id = "tr_cyc1";
        cyc1.FromState = "cond_move_gate";
        cyc1.ToState = "cond_b";
        TransitionDefinition cyc2;
        cyc2.Id = "tr_cyc2";
        cyc2.FromState = "cond_b";
        cyc2.ToState = "cond_move_gate";
        cycleDef.Transitions.push_back(cyc1);
        cycleDef.Transitions.push_back(cyc2);

        std::string cycDiag;
        auto cycProg = CompiledControllerProgram::Compile(cycleDef, rig, MakeClipMap(cycleDef), &cycDiag);
        Check(cycProg == nullptr, "Conduit cycle must fail compilation");
    }

    void TestWave1EditorAuthoringAndCanvas() {
        std::cout << "[Test] TestWave1EditorAuthoringAndCanvas\n";
        AnimationStudioPanel panel;
        panel.NewControllerDocument("Wave1CanvasTest");

        ParameterDefinition pGrounded = MakeBoolParam("p_grounded", "IsGrounded", true);
        Check(panel.AddControllerParameter(pGrounded), "AddControllerParameter failed");
        Check(panel.AddControllerState(MakeClipState("st_idle", "Idle", "", { 0.0f, 0.0f })), "Add Idle state failed");
        Check(panel.AddControllerState(MakeClipState("st_run", "Run", "", { 220.0f, 0.0f })), "Add Run state failed");

        StateAliasDefinition alias;
        alias.Id = "alias_1";
        alias.Name = "GroundStates";
        alias.MemberStateIds = { "st_idle", "st_run" };
        alias.GraphPosition = { 60.0f, -120.0f };
        std::string err;
        Check(panel.AddControllerStateAlias(alias, &err), "AddControllerStateAlias failed");

        ConduitDefinition conduit;
        conduit.Id = "cond_1";
        conduit.Name = "Gate1";
        conduit.ConditionGroups.push_back(MakeBoolTrueGroup("p_grounded"));
        conduit.GraphPosition = { 260.0f, -120.0f };
        Check(panel.AddControllerConduit(conduit, &err), "AddControllerConduit failed");

        TransitionDefinition tr;
        tr.Id = "tr_alias_to_cond";
        tr.FromState = "alias_1";
        tr.ToState = "cond_1";
        Check(panel.AddControllerTransition(tr, &err), "Add transition Alias -> Conduit failed");

        const NodeCanvasModel model = panel.BuildControllerCanvasModel();
        // Expect AnyState (1) + 2 States + 1 Alias + 1 Conduit = 5 nodes
        Check(model.Nodes.size() == 5, "Canvas node count mismatch for Wave 1 graph");
        Check(model.Wires.size() == 1, "Canvas wire count mismatch for Alias -> Conduit");

        bool hasAliasCatalog = false;
        bool hasConduitCatalog = false;
        for (const auto& entry : model.Catalog) {
            if (entry.TypeID == "StateAlias") hasAliasCatalog = true;
            if (entry.TypeID == "Conduit") hasConduitCatalog = true;
        }
        Check(hasAliasCatalog && hasConduitCatalog, "Canvas catalog must expose StateAlias and Conduit");

        // Tagged IDs must be distinct
        bool sawAliasNode = false;
        bool sawConduitNode = false;
        for (const auto& n : model.Nodes) {
            if ((n.ID & 0xF0000000ULL) == 0x20000000ULL) {
                sawAliasNode = true;
                Check(n.Inputs.empty() && n.Outputs.size() == 1, "StateAlias node should only expose Output pin");
            }
            if ((n.ID & 0xF0000000ULL) == 0x30000000ULL) {
                sawConduitNode = true;
                Check(n.Inputs.size() == 1 && n.Outputs.size() == 1, "Conduit node should expose Input and Output pins");
            }
        }
        Check(sawAliasNode && sawConduitNode, "Tagged canvas IDs for StateAlias and Conduit missing");

        // Remove & Undo/Redo round-trip
        Check(panel.RemoveControllerConduit("cond_1", &err), "RemoveControllerConduit failed");
        Check(panel.ControllerDocument().GetDefinition().Conduits.empty(), "Conduit should be removed");
        Check(panel.ControllerDocument().Undo(), "Undo RemoveControllerConduit failed");
        Check(panel.ControllerDocument().GetDefinition().Conduits.size() == 1, "Undo should restore Conduit");
        Check(panel.ControllerDocument().Redo(), "Redo RemoveControllerConduit failed");
        Check(panel.ControllerDocument().GetDefinition().Conduits.empty(), "Redo should remove Conduit again");
    }

    void TestSubStateMachineMultiLevelFlattening() {
        std::cout << "[Test] TestSubStateMachineMultiLevelFlattening\n";
        auto rig = BuildTestRig();

        AnimatorControllerDefinition def;
        def.Id = "ctrl_subfsm";
        def.Name = "SubFSMController";
        def.CompatibilitySignature = SkeletonDefinition::ComputeSignature(rig->GetBones());
        def.Parameters.push_back(MakeBoolParam("p_air", "InAir", false));
        def.Parameters.push_back(MakeBoolParam("p_stun", "Stunned", false));
        def.Parameters.push_back(MakeFloatParam("p_speed", "Speed", 0.0f));

        // 3-level hierarchy: Root -> Locomotion -> Grounded -> Walk
        SubStateMachineDefinition subLoco;
        subLoco.Id = "sub_loco";
        subLoco.Name = "Locomotion";
        subLoco.EntryStateId = "sub_grounded";
        def.SubStateMachines.push_back(subLoco);

        SubStateMachineDefinition subGrounded;
        subGrounded.Id = "sub_grounded";
        subGrounded.Name = "Grounded";
        subGrounded.ParentSubMachineId = "sub_loco";
        subGrounded.EntryStateId = "st_walk";
        def.SubStateMachines.push_back(subGrounded);

        SubStateMachineDefinition subAir;
        subAir.Id = "sub_air";
        subAir.Name = "InAir";
        subAir.EntryStateId = "st_fall";
        def.SubStateMachines.push_back(subAir);

        StateDefinition idle = MakeClipState("st_idle", "Idle", "idle.kiteasset", { 0.0f, 0.0f });
        StateDefinition walk = MakeClipState("st_walk", "Walk", "walk.kiteasset", { 220.0f, 0.0f });
        walk.ParentSubMachineId = "sub_grounded";
        StateDefinition stun = MakeClipState("st_stun", "Stun", "stun.kiteasset", { 220.0f, 160.0f });
        stun.ParentSubMachineId = "sub_loco";
        StateDefinition fall = MakeClipState("st_fall", "Fall", "fall.kiteasset", { 440.0f, 0.0f });
        fall.ParentSubMachineId = "sub_air";
        def.States = { idle, walk, stun, fall };
        def.EntryStateId = "st_idle";

        // Transition into sub_loco should recursively resolve EntryStateId -> st_walk
        TransitionDefinition tEnterLoco;
        tEnterLoco.Id = "tr_enter_loco";
        tEnterLoco.FromState = "st_idle";
        tEnterLoco.ToState = "sub_loco";
        tEnterLoco.ConditionGroups.push_back(MakeFloatGreaterGroup("p_speed", 0.5f));
        def.Transitions.push_back(tEnterLoco);

        // Transition out of sub_loco to sub_air should fan-out from descendants (st_walk, st_stun) -> st_fall
        TransitionDefinition tExitLoco;
        tExitLoco.Id = "tr_loco_air";
        tExitLoco.FromState = "sub_loco";
        tExitLoco.ToState = "sub_air";
        tExitLoco.ConditionGroups.push_back(MakeBoolTrueGroup("p_air"));
        def.Transitions.push_back(tExitLoco);

        // Scoped AnyState inside sub_loco should attach ONLY to Locomotion descendants (not Idle or Fall)
        TransitionDefinition tScopedAny;
        tScopedAny.Id = "tr_scoped_stun";
        tScopedAny.IsAnyState = true;
        tScopedAny.ScopeSubMachineId = "sub_loco";
        tScopedAny.ToState = "st_stun";
        tScopedAny.ConditionGroups.push_back(MakeBoolTrueGroup("p_stun"));
        def.Transitions.push_back(tScopedAny);

        std::vector<std::string> errs;
        Check(def.Validate(&errs), "Multi-level SubStateMachine controller should validate");
        if (!errs.empty()) {
            for (const auto& e : errs) std::cerr << "  validate err: " << e << "\n";
        }

        // Round-trip save/load .kiteasset
        const std::filesystem::path tmpPath = std::filesystem::temp_directory_path() / "kite_m59_subfsm_test.kiteasset";
        std::string ioErr;
        Check(AnimationAssetCodec::SaveAnimatorController(tmpPath.string(), def, &ioErr), "Save SubFSM controller failed");
        AnimatorControllerDefinition loaded;
        Check(AnimationAssetCodec::LoadAnimatorController(tmpPath.string(), loaded, &ioErr), "Load SubFSM controller failed");
        std::error_code ec;
        std::filesystem::remove(tmpPath, ec);
        Check(loaded.SubStateMachines.size() == 3, "Loaded SubStateMachines count mismatch");
        Check(loaded.FindState("st_walk") && loaded.FindState("st_walk")->ParentSubMachineId == "sub_grounded",
              "Loaded Walk ParentSubMachineId mismatch");

        std::string diag;
        auto prog = CompiledControllerProgram::Compile(loaded, rig, MakeClipMap(loaded), &diag);
        Check(prog != nullptr, "Multi-level SubStateMachine compile should succeed");
        if (!prog) {
            std::cerr << "  compile diag: " << diag << "\n";
            return;
        }

        const int32_t idleIdx = prog->FindStateIndex("st_idle");
        const int32_t walkIdx = prog->FindStateIndex("st_walk");
        const int32_t stunIdx = prog->FindStateIndex("st_stun");
        const int32_t fallIdx = prog->FindStateIndex("st_fall");
        Check(walkIdx >= 0 && prog->States[static_cast<size_t>(walkIdx)].HierarchyPath == "Root / Locomotion / Grounded / Walk",
              "Walk HierarchyPath must be 'Root / Locomotion / Grounded / Walk'");
        Check(fallIdx >= 0 && prog->States[static_cast<size_t>(fallIdx)].HierarchyPath == "Root / InAir / Fall",
              "Fall HierarchyPath must be 'Root / InAir / Fall'");

        bool foundEntryEnter = false;
        bool foundWalkExitToFall = false;
        bool foundStunExitToFall = false;
        bool foundScopedAnyFromWalk = false;
        bool foundIllegalAnyFromFall = false;
        bool foundIllegalAnyFromIdle = false;
        for (const auto& ct : prog->Transitions) {
            if (ct.SourceTransitionId == "tr_enter_loco" && ct.FromStateIndex == idleIdx && ct.ToStateIndex == walkIdx) {
                foundEntryEnter = true;
            }
            if (ct.SourceTransitionId == "tr_loco_air" && ct.ToStateIndex == fallIdx) {
                if (ct.FromStateIndex == walkIdx) foundWalkExitToFall = true;
                if (ct.FromStateIndex == stunIdx) foundStunExitToFall = true;
            }
            if (ct.SourceTransitionId == "tr_scoped_stun" && ct.ToStateIndex == stunIdx) {
                if (ct.FromStateIndex == walkIdx) foundScopedAnyFromWalk = true;
                if (ct.FromStateIndex == fallIdx) foundIllegalAnyFromFall = true;
                if (ct.FromStateIndex == idleIdx) foundIllegalAnyFromIdle = true;
            }
        }
        Check(foundEntryEnter, "Transition to SubStateMachine must resolve recursively to Walk");
        Check(foundWalkExitToFall && foundStunExitToFall, "Transition out of SubStateMachine must fan-out from Walk and Stun");
        Check(foundScopedAnyFromWalk, "Scoped AnyState must attach to Locomotion descendant Walk");
        Check(!foundIllegalAnyFromFall && !foundIllegalAnyFromIdle, "Scoped AnyState must NOT leak outside Locomotion");

        // Verify runtime stepping through Idle -> Walk -> Stun -> Fall
        AnimatorInstanceState inst;
        inst.Initialize(prog);
        inst.SetFloat("Speed", 1.5f);
        inst.StepFixed(0.05f);
        inst.StepFixed(0.30f);
        Check(inst.GetCurrentStateName() == "Walk", "Runtime should enter Walk via recursive SubFSM entry");
        inst.SetBool("Stunned", true);
        inst.StepFixed(0.05f);
        inst.StepFixed(0.30f);
        Check(inst.GetCurrentStateName() == "Stun", "Runtime should transition Walk -> Stun via scoped AnyState");
        inst.SetBool("InAir", true);
        inst.StepFixed(0.05f);
        inst.StepFixed(0.30f);
        Check(inst.GetCurrentStateName() == "Fall", "Runtime should exit SubFSM Stun -> Fall");
    }

    void TestSubStateMachineCycleAndGrouping() {
        std::cout << "[Test] TestSubStateMachineCycleAndGrouping\n";
        auto rig = BuildTestRig();

        // 1. Parent cycle rejection
        AnimatorControllerDefinition cycDef;
        cycDef.Id = "ctrl_sub_cycle";
        cycDef.Name = "CycleSub";
        cycDef.CompatibilitySignature = SkeletonDefinition::ComputeSignature(rig->GetBones());
        SubStateMachineDefinition sa; sa.Id = "sub_a"; sa.Name = "A"; sa.ParentSubMachineId = "sub_b";
        SubStateMachineDefinition sb; sb.Id = "sub_b"; sb.Name = "B"; sb.ParentSubMachineId = "sub_a";
        cycDef.SubStateMachines = { sa, sb };
        cycDef.States.push_back(MakeClipState("st_x", "X", "x.kiteasset"));
        cycDef.EntryStateId = "st_x";
        std::vector<std::string> errs;
        Check(!cycDef.Validate(&errs), "Cyclic SubStateMachine hierarchy must fail validation");
        std::string diag;
        Check(CompiledControllerProgram::Compile(cycDef, rig, MakeClipMap(cycDef), &diag) == nullptr,
              "Cyclic SubStateMachine hierarchy must fail compilation");

        // 2. Editor grouping, scope filtering, breadcrumb, move scope & Undo/Redo
        AnimationStudioPanel panel;
        panel.NewControllerDocument("GroupingTest");
        Check(panel.AddControllerState(MakeClipState("st_idle", "Idle", "", { 0.0f, 0.0f })), "Add Idle failed");
        Check(panel.AddControllerState(MakeClipState("st_walk", "Walk", "", { 200.0f, 0.0f })), "Add Walk failed");
        Check(panel.AddControllerState(MakeClipState("st_run", "Run", "", { 400.0f, 0.0f })), "Add Run failed");
        Check(panel.SetControllerEntryState("st_idle"), "Set Entry Idle failed");

        TransitionDefinition tIW; tIW.Id = "t_iw"; tIW.FromState = "st_idle"; tIW.ToState = "st_walk";
        TransitionDefinition tWR; tWR.Id = "t_wr"; tWR.FromState = "st_walk"; tWR.ToState = "st_run";
        TransitionDefinition tRI; tRI.Id = "t_ri"; tRI.FromState = "st_run"; tRI.ToState = "st_idle";
        Check(panel.AddControllerTransition(tIW), "Add Idle->Walk failed");
        Check(panel.AddControllerTransition(tWR), "Add Walk->Run failed");
        Check(panel.AddControllerTransition(tRI), "Add Run->Idle failed");

        AnimationId locoSubId;
        std::string err;
        Check(panel.GroupStatesIntoSubStateMachine({ "st_walk", "st_run" }, "Locomotion", &locoSubId, &err),
              "GroupStatesIntoSubStateMachine failed");
        Check(!locoSubId.empty(), "Grouped SubStateMachine ID must be non-empty");

        const auto& groupedDef = panel.ControllerDocument().GetDefinition();
        Check(groupedDef.SubStateMachines.size() == 1, "Expected 1 SubStateMachine after grouping");
        Check(groupedDef.FindState("st_walk")->ParentSubMachineId == locoSubId &&
              groupedDef.FindState("st_run")->ParentSubMachineId == locoSubId &&
              groupedDef.FindState("st_idle")->ParentSubMachineId.empty(),
              "Grouped states must carry new ParentSubMachineId while Idle stays at Root");

        // Root canvas shows AnyState + Idle + Locomotion (NOT Walk or Run)
        const NodeCanvasModel rootModel = panel.BuildControllerCanvasModel();
        Check(rootModel.Nodes.size() == 3, "Root canvas should show AnyState, Idle, and Locomotion container");
        bool hasSubCatalog = false;
        for (const auto& entry : rootModel.Catalog) {
            if (entry.TypeID == "SubStateMachine") hasSubCatalog = true;
        }
        Check(hasSubCatalog, "Canvas catalog must expose SubStateMachine");

        // Enter SubStateMachine and verify breadcrumb + scoped canvas
        Check(panel.EnterSubStateMachine(locoSubId), "EnterSubStateMachine failed");
        const auto crumbs = panel.GetSubMachineBreadcrumb();
        Check(crumbs.size() == 2 && crumbs[0].second == "Root" && crumbs[1].second == "Locomotion",
              "Breadcrumb must be Root > Locomotion");
        const NodeCanvasModel subModel = panel.BuildControllerCanvasModel();
        Check(subModel.Nodes.size() == 3, "Sub-FSM canvas should show Scoped AnyState, Walk, and Run");
        Check(subModel.Wires.size() == 1, "Sub-FSM canvas should show internal Walk -> Run wire");

        // Move state back to Root and verify ExitToParentSubStateMachine
        Check(panel.MoveStateToSubMachine("st_run", "", &err), "MoveStateToSubMachine to Root failed");
        Check(panel.ControllerDocument().GetDefinition().FindState("st_run")->ParentSubMachineId.empty(),
              "Run should be back at Root scope");
        Check(panel.ExitToParentSubStateMachine(), "ExitToParentSubStateMachine failed");
        Check(panel.GetActiveSubMachineId().empty(), "Active scope should be Root after exit");

        // Undo/Redo restores grouping cleanly
        Check(panel.ControllerDocument().Undo(), "Undo MoveStateToSubMachine failed");
        Check(panel.ControllerDocument().GetDefinition().FindState("st_run")->ParentSubMachineId == locoSubId,
              "Undo should move Run back into Locomotion");
        Check(panel.ControllerDocument().Undo(), "Undo GroupStatesIntoSubStateMachine failed");
        Check(panel.ControllerDocument().GetDefinition().SubStateMachines.empty(),
              "Undo should remove grouped SubStateMachine");
        Check(panel.ControllerDocument().Redo(), "Redo GroupStatesIntoSubStateMachine failed");
        Check(panel.ControllerDocument().GetDefinition().SubStateMachines.size() == 1,
              "Redo should restore grouped SubStateMachine");
    }

    void TestVisualPoseGraphCanvasAndDAGCompile() {
        std::cout << "[Test] TestVisualPoseGraphCanvasAndDAGCompile\n";
        auto rig = BuildTestRig();

        AnimationStudioPanel panel;
        panel.NewControllerDocument("PoseGraphTest");
        Check(panel.AddControllerState(MakeClipState("st_idle", "Idle", "idle.kiteasset")), "Add Idle state failed");
        Check(panel.SetControllerEntryState("st_idle"), "Set Entry Idle failed");

        std::string err;
        Check(panel.InitializeDefaultPoseGraph(&err), "InitializeDefaultPoseGraph failed");
        Check(panel.AddControllerPoseGraphNode("SaveCachedPose", "CacheBase", ""), "Add SaveCachedPose failed");
        Check(panel.AddControllerPoseGraphNode("ApplyFootIK", "FootIK", ""), "Add ApplyFootIK failed");
        Check(panel.AddControllerPoseGraphNode("UseCachedPose", "ReuseBase", ""), "Add UseCachedPose failed");

        // Grab node IDs and bind matching CacheName for SaveCachedPose / UseCachedPose
        AnimationId idSM, idOut, idSave, idFootIK, idUse;
        const auto& pgNodes = panel.ControllerDocument().GetDefinition().PoseGraphNodes;
        for (size_t i = 0; i < pgNodes.size(); ++i) {
            const auto& n = pgNodes[i];
            if (n.NodeType == "StateMachine") idSM = n.Id;
            else if (n.NodeType == "OutputPose") idOut = n.Id;
            else if (n.NodeType == "SaveCachedPose") {
                idSave = n.Id;
                PoseGraphNodeDefinition upd = n;
                upd.CacheName = "BasePose";
                Check(panel.UpdateControllerPoseGraphNode(i, upd, &err), "Set SaveCachedPose CacheName failed");
            } else if (n.NodeType == "ApplyFootIK") idFootIK = n.Id;
            else if (n.NodeType == "UseCachedPose") {
                idUse = n.Id;
                PoseGraphNodeDefinition upd = n;
                upd.CacheName = "BasePose";
                Check(panel.UpdateControllerPoseGraphNode(i, upd, &err), "Set UseCachedPose CacheName failed");
            }
        }
        Check(!idSM.empty() && !idOut.empty() && !idSave.empty() && !idFootIK.empty() && !idUse.empty(),
              "All PoseGraph node IDs must be populated");

        // Wire: StateMachine -> SaveCachedPose -> ApplyFootIK -> OutputPose, plus SaveCachedPose -> UseCachedPose
        Check(panel.AddControllerPoseGraphLink(idSM, idSave, "Input", &err), "Link SM->SaveCachedPose failed");
        Check(panel.AddControllerPoseGraphLink(idSave, idFootIK, "Input", &err), "Link SaveCachedPose->ApplyFootIK failed");
        Check(panel.AddControllerPoseGraphLink(idFootIK, idOut, "Input", &err), "Link ApplyFootIK->OutputPose failed");
        Check(panel.AddControllerPoseGraphLink(idSave, idUse, "Input", &err), "Link SaveCachedPose->UseCachedPose failed");

        // Cycle link must be rejected by editor helper
        Check(!panel.AddControllerPoseGraphLink(idFootIK, idSave, "Input", &err),
              "Cycle link ApplyFootIK->SaveCachedPose must be rejected");

        // Verify PoseGraph canvas model properties
        panel.SetControllerGraphSubMode(ControllerGraphSubMode::PoseGraph);
        Check(panel.GetControllerGraphSubMode() == ControllerGraphSubMode::PoseGraph, "SubMode switch to PoseGraph failed");
        const NodeCanvasModel pgModel = panel.BuildPoseGraphCanvasModel();
        Check(!pgModel.StateMachineEdgeRouting, "PoseGraph canvas must use data-flow routing (StateMachineEdgeRouting=false)");
        Check(pgModel.Nodes.size() == 5, "PoseGraph canvas should have 5 authored nodes");
        Check(pgModel.Wires.size() == 4, "PoseGraph canvas should have 4 explicit links");
        Check(pgModel.Catalog.size() >= 14, "PoseGraph catalog must expose >= 14 PoseVM node types");

        // Round-trip save/load .kiteasset and compile DAG
        const std::filesystem::path tmpPath = std::filesystem::temp_directory_path() / "kite_m59_posegraph_test.kiteasset";
        std::string ioErr;
        Check(AnimationAssetCodec::SaveAnimatorController(tmpPath.string(), panel.ControllerDocument().GetDefinition(), &ioErr),
              "Save PoseGraph controller failed");
        AnimatorControllerDefinition loaded;
        Check(AnimationAssetCodec::LoadAnimatorController(tmpPath.string(), loaded, &ioErr),
              "Load PoseGraph controller failed");
        std::error_code ec;
        std::filesystem::remove(tmpPath, ec);
        Check(loaded.PoseGraphNodes.size() == 5 && loaded.PoseGraphLinks.size() == 4,
              "Round-tripped PoseGraph nodes/links count mismatch");

        std::string diag;
        auto prog = CompiledControllerProgram::Compile(loaded, rig, MakeClipMap(loaded), &diag);
        Check(prog != nullptr, "Compiled PoseGraph DAG should succeed");
        if (!prog) {
            std::cerr << "  posegraph compile diag: " << diag << "\n";
        }
        if (prog) {
            Check(prog->PoseNodeToOpIndex.count(idSave) > 0 && prog->PoseNodeToOpIndex.at(idSave) >= 0,
                  "SaveCachedPose should map to compiled PoseVM op index");
            Check(prog->PoseNodeToOpIndex.count(idFootIK) > 0 && prog->PoseNodeToOpIndex.at(idFootIK) >= 0,
                  "ApplyFootIK should map to compiled PoseVM op index");
            AnimatorInstanceState inst;
            inst.Initialize(prog);
            inst.StepFixed(1.0f / 60.0f);
            Check(inst.GetCurrentStateName() == "Idle", "Runtime stepping PoseGraph controller should stay on Idle");
        }

        // Cyclic raw definition must fail CompiledControllerProgram::Compile
        AnimatorControllerDefinition cyclic = loaded;
        PoseGraphLinkDefinition badLink;
        badLink.Id = "bad_cycle_lk";
        badLink.FromNodeId = idFootIK;
        badLink.ToNodeId = idSave;
        badLink.InputPin = "Input";
        cyclic.PoseGraphLinks.push_back(badLink);
        std::string cycDiag;
        Check(CompiledControllerProgram::Compile(cyclic, rig, MakeClipMap(cyclic), &cycDiag) == nullptr,
              "Cyclic PoseGraph DAG must fail compilation");
    }

} // namespace

int main() {
    TestStateAliasCodecAndFlattening();
    TestConduitContractionAndCycleRejection();
    TestWave1EditorAuthoringAndCanvas();
    TestSubStateMachineMultiLevelFlattening();
    TestSubStateMachineCycleAndGrouping();
    TestVisualPoseGraphCanvasAndDAGCompile();

    if (g_Failures > 0) {
        std::cerr << "\nKiteM59AnimatorArchitectureTests FAILED with " << g_Failures << " failure(s).\n";
        return 1;
    }
    std::cout << "\nKiteM59AnimatorArchitectureTests PASSED (Waves 1, 2 & 3).\n";
    return 0;
}
