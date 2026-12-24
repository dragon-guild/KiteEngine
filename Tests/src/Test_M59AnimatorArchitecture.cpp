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
#include <Kite/AnimationMontage.hpp>
#include <Kite/AnimationResources.hpp>
#include <Kite/AnimationStudioPanel.hpp>
#include <Kite/AssetLinter.hpp>
#include <Kite/AssetSerializer.hpp>
#include <Kite/CompiledControllerProgram.hpp>
#include <Kite/DistanceMatching.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/Skeleton.hpp>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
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
        // Expect 2 States + 1 Alias + 1 Conduit = 4 nodes (AnyState is hidden when unused)
        Check(model.Nodes.size() == 4, "Canvas node count mismatch for Wave 1 graph (unused AnyState hidden)");
        panel.ShowAnyStateInActiveScope({ 42.0f, -15.0f });
        const NodeCanvasModel withAny = panel.BuildControllerCanvasModel();
        Check(withAny.Nodes.size() == 5, "AnyState should appear when explicitly shown");
        bool anyAtSpawn = false;
        for (const auto& n : withAny.Nodes) {
            if (n.ID == 1ULL && std::abs(n.Position[0] - 42.0f) < 1e-3f && std::abs(n.Position[1] + 15.0f) < 1e-3f) anyAtSpawn = true;
        }
        Check(anyAtSpawn, "AnyState should spawn at requested graph position");
        panel.SetAnyStatePositionInActiveScope({ 120.0f, 30.0f });
        const NodeCanvasModel movedAny = panel.BuildControllerCanvasModel();
        bool anyMoved = false;
        for (const auto& n : movedAny.Nodes) {
            if (n.ID == 1ULL && std::abs(n.Position[0] - 120.0f) < 1e-3f && std::abs(n.Position[1] - 30.0f) < 1e-3f) anyMoved = true;
        }
        Check(anyMoved, "AnyState should move to updated graph position");
        panel.HideAnyStateInActiveScope();
        Check(panel.BuildControllerCanvasModel().Nodes.size() == 4, "AnyState should hide again when dismissed");
        size_t realWireCount = 0;
        size_t dashedGuideCount = 0;
        for (const auto& w : model.Wires) {
            if (w.NonInteractive && w.Dashed && w.WireID == 0) ++dashedGuideCount;
            else if (!w.NonInteractive && w.WireID > 0) ++realWireCount;
        }
        Check(realWireCount == 1, "Canvas real transition wire count mismatch for Alias -> Conduit");
        Check(dashedGuideCount == 2, "Canvas should emit 2 dashed membership guide wires into StateAlias");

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

        // Root canvas shows Idle + Locomotion (NOT Walk/Run, and unused AnyState hidden)
        const NodeCanvasModel rootModel = panel.BuildControllerCanvasModel();
        Check(rootModel.Nodes.size() == 2, "Root canvas should show Idle and Locomotion container (unused AnyState hidden)");
        Check(rootModel.Wires.size() == 2, "Root canvas should show Idle->Locomotion and projected Locomotion->Idle wires");
        bool hasSubCatalog = false;
        for (const auto& entry : rootModel.Catalog) {
            if (entry.TypeID == "SubStateMachine") hasSubCatalog = true;
        }
        Check(hasSubCatalog, "Canvas catalog must expose SubStateMachine");

        // Enter SubStateMachine and verify breadcrumb + scoped canvas (no unused AnyState or (Up) Root portal)
        Check(panel.EnterSubStateMachine(locoSubId), "EnterSubStateMachine failed");
        const auto crumbs = panel.GetSubMachineBreadcrumb();
        Check(crumbs.size() == 2 && crumbs[0].second == "Root" && crumbs[1].second == "Locomotion",
              "Breadcrumb must be Root > Locomotion");
        const NodeCanvasModel subModel = panel.BuildControllerCanvasModel();
        Check(subModel.Nodes.size() == 2, "Sub-FSM canvas should show Walk and Run (unused AnyState and (Up) Root hidden)");
        Check(subModel.Wires.size() == 1, "Sub-FSM canvas should show internal Walk -> Run wire (Run -> Idle was re-targeted to Locomotion -> Idle on group)");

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

    void TestAssetLinterA011ToA014() {
        std::cout << "[Test] TestAssetLinterA011ToA014\n";
        const std::filesystem::path scratch = std::filesystem::temp_directory_path() / "kite_m59_linter_test";
        std::error_code ec;
        std::filesystem::remove_all(scratch, ec);
        const std::filesystem::path assetsDir = scratch / "assets";
        std::filesystem::create_directories(assetsDir);

        auto rig = BuildTestRig();
        SkeletonDefinition skelDef;
        skelDef.Id = "skel_m59_lint";
        skelDef.Name = "M59LintRig";
        skelDef.CompatibilitySignature = SkeletonDefinition::ComputeSignature(rig->GetBones());
        skelDef.Bones = rig->GetBones();
        Check(AnimationAssetCodec::SaveSkeleton((assetsDir / "Rig.kiteasset").string(), skelDef), "Save lint rig failed");

        const std::string sceneYaml =
            "Scene: Main\n"
            "Entities:\n"
            "  - Entity: 1\n"
            "    TagComponent:\n      Tag: Actor\n"
            "    TransformComponent:\n      Translation: [0, 0, 0]\n      Rotation: [1, 0, 0, 0]\n      Scale: [1, 1, 1]\n"
            "    AnimatorComponent:\n      ControllerPath: Ctrl.kiteasset\n";
        FileSystem::WriteTextFile((assetsDir / "Start.kitescene").string(), sceneYaml);

        const std::filesystem::path projPath = scratch / "Project.kiteproj";
        FileSystem::WriteTextFile(projPath.string(),
            "Project:\n"
            "  SchemaVersion: 2\n"
            "  Name: M59Lint\n"
            "  StartScene: Start.kitescene\n"
            "  AssetDirectory: assets\n");

        auto hasDiag = [](const AssetLintReport& rep, CookGraphDiagnosticSeverity sev, const char* code) {
            for (const auto& d : rep.Diagnostics) {
                if (d.Severity == sev && d.Code == code) return true;
            }
            return false;
        };
        auto hasAnyM59Diag = [](const AssetLintReport& rep) {
            for (const auto& d : rep.Diagnostics) {
                if (d.Code == "A011" || d.Code == "A012" || d.Code == "A013" || d.Code == "A014") return true;
            }
            return false;
        };

        // Valid hierarchical controller must emit 0 A011–A014 diagnostics.
        AnimatorControllerDefinition validCtrl;
        validCtrl.Id = "ctrl_valid_m59";
        validCtrl.Name = "ValidM59";
        validCtrl.SkeletonRef = "Rig.kiteasset";
        validCtrl.CompatibilitySignature = skelDef.CompatibilitySignature;
        SubStateMachineDefinition vSub;
        vSub.Id = "sub_v"; vSub.Name = "Loco"; vSub.EntryStateId = "st_v1";
        validCtrl.SubStateMachines.push_back(vSub);
        StateDefinition vSt1 = MakeClipState("st_v1", "Idle", "");
        vSt1.ParentSubMachineId = "sub_v";
        StateDefinition vSt2 = MakeClipState("st_v2", "Walk", "");
        validCtrl.States = { vSt1, vSt2 };
        validCtrl.EntryStateId = "sub_v";
        StateAliasDefinition vAlias;
        vAlias.Id = "al_v"; vAlias.Name = "VAlias"; vAlias.MemberStateIds = { "st_v1" };
        validCtrl.StateAliases.push_back(vAlias);
        ConduitDefinition vCond;
        vCond.Id = "cd_v"; vCond.Name = "VGate";
        validCtrl.Conduits.push_back(vCond);
        TransitionDefinition vT1; vT1.Id = "vt1"; vT1.FromState = "al_v"; vT1.ToState = "cd_v";
        TransitionDefinition vT2; vT2.Id = "vt2"; vT2.FromState = "cd_v"; vT2.ToState = "st_v2";
        validCtrl.Transitions = { vT1, vT2 };
        PoseGraphNodeDefinition pSM; pSM.Id = "p_sm"; pSM.Name = "SM"; pSM.NodeType = "StateMachine";
        PoseGraphNodeDefinition pOut; pOut.Id = "p_out"; pOut.Name = "Out"; pOut.NodeType = "OutputPose";
        validCtrl.PoseGraphNodes = { pSM, pOut };
        validCtrl.PoseGraphLinks.push_back({ "pl_1", "p_sm", "p_out", "Input" });
        Check(AnimationAssetCodec::SaveAnimatorController((assetsDir / "Ctrl.kiteasset").string(), validCtrl), "Save valid ctrl failed");
        const AssetLintReport repValid = AssetLinter::LintProject(projPath);
        Check(!hasAnyM59Diag(repValid), "Valid M59 controller must produce 0 A011-A014 diagnostics");

        // Negative DSL file bypassing Validate() to trigger all A011-A014 checks.
        const std::string badCtrlDsl =
            "AnimatorController {\n"
            "    version: 1\n"
            "    id: \"ctrl_bad_m59\"\n"
            "    name: \"BadM59\"\n"
            "    skeletonRef: \"Rig.kiteasset\"\n"
            "    entryState: \"st_a\"\n"
            "    State {\n        id: \"st_a\"\n        name: \"A\"\n        nodeType: \"Clip\"\n    }\n"
            "    StateAlias {\n        id: \"al_empty\"\n        name: \"EmptyAlias\"\n    }\n"
            "    StateAlias {\n        id: \"al_dang\"\n        name: \"DanglingAlias\"\n"
            "        Member { stateId: \"st_missing\" }\n"
            "    }\n"
            "    Conduit {\n        id: \"cd_dead\"\n        name: \"DeadConduit\"\n    }\n"
            "    Conduit {\n        id: \"cd_c1\"\n        name: \"C1\"\n    }\n"
            "    Conduit {\n        id: \"cd_c2\"\n        name: \"C2\"\n    }\n"
            "    SubStateMachine {\n        id: \"sub_noentry\"\n        name: \"NoEntry\"\n    }\n"
            "    SubStateMachine {\n        id: \"sub_cyc1\"\n        name: \"S1\"\n        parentSubMachineId: \"sub_cyc2\"\n        entryStateId: \"st_a\"\n    }\n"
            "    SubStateMachine {\n        id: \"sub_cyc2\"\n        name: \"S2\"\n        parentSubMachineId: \"sub_cyc1\"\n        entryStateId: \"st_a\"\n    }\n"
            "    Transition {\n        id: \"tc1\"\n        fromState: \"cd_c1\"\n        toState: \"cd_c2\"\n    }\n"
            "    Transition {\n        id: \"tc2\"\n        fromState: \"cd_c2\"\n        toState: \"cd_c1\"\n    }\n"
            "    PoseGraphNode {\n        id: \"pg_1\"\n        name: \"N1\"\n        nodeType: \"ApplyFootIK\"\n    }\n"
            "    PoseGraphNode {\n        id: \"pg_2\"\n        name: \"N2\"\n        nodeType: \"ApplyLookAtIK\"\n    }\n"
            "    PoseGraphNode {\n        id: \"pg_out\"\n        name: \"Output\"\n        nodeType: \"OutputPose\"\n    }\n"
            "    PoseGraphLink {\n        id: \"lk_1\"\n        fromNodeId: \"pg_1\"\n        toNodeId: \"pg_2\"\n        inputPin: \"Input\"\n    }\n"
            "    PoseGraphLink {\n        id: \"lk_2\"\n        fromNodeId: \"pg_2\"\n        toNodeId: \"pg_1\"\n        inputPin: \"Input\"\n    }\n"
            "}\n";
        FileSystem::WriteIdentifiedTextFile((assetsDir / "Ctrl.kiteasset").string(), badCtrlDsl);
        const AssetLintReport repBad = AssetLinter::LintProject(projPath);
        Check(hasDiag(repBad, CookGraphDiagnosticSeverity::Warning, "A011"), "Empty StateAlias must emit Warning A011");
        Check(hasDiag(repBad, CookGraphDiagnosticSeverity::Error, "A011"), "Dangling StateAlias must emit Error A011");
        Check(hasDiag(repBad, CookGraphDiagnosticSeverity::Warning, "A012"), "Dead-end Conduit must emit Warning A012");
        Check(hasDiag(repBad, CookGraphDiagnosticSeverity::Error, "A012"), "Cyclic Conduit must emit Error A012");
        Check(hasDiag(repBad, CookGraphDiagnosticSeverity::Error, "A013"), "Missing Entry / Cyclic SubFSM must emit Error A013");
        Check(hasDiag(repBad, CookGraphDiagnosticSeverity::Error, "A014"), "Cyclic PoseGraph must emit Error A014");
        Check(hasDiag(repBad, CookGraphDiagnosticSeverity::Warning, "A014"), "Disconnected OutputPose must emit Warning A014");

        std::filesystem::remove_all(scratch, ec);
    }

    void TestLiveBreadcrumbTracing() {
        std::cout << "[Test] TestLiveBreadcrumbTracing\n";
        const std::filesystem::path scratch = std::filesystem::temp_directory_path() / "kite_m59_trace_test";
        std::error_code ec;
        std::filesystem::remove_all(scratch, ec);
        std::filesystem::create_directories(scratch);

        auto rig = BuildTestRig();
        SkeletonDefinition skelDef;
        skelDef.Id = "skel_m59_trace";
        skelDef.Name = "M59TraceRig";
        skelDef.CompatibilitySignature = SkeletonDefinition::ComputeSignature(rig->GetBones());
        skelDef.Bones = rig->GetBones();
        const auto skelPath = scratch / "Rig.kiteasset";
        Check(AnimationAssetCodec::SaveSkeleton(skelPath.string(), skelDef), "Save trace rig failed");

        AnimationClipDefinition clipDef;
        clipDef.Id = "clip_trace";
        clipDef.Name = "TraceClip";
        clipDef.SkeletonRef = skelPath.string();
        clipDef.CompatibilitySignature = skelDef.CompatibilitySignature;
        clipDef.Duration = 1.0f;
        clipDef.FrameRate = 30.0f;
        const auto clipPath = scratch / "TraceClip.kiteasset";
        Check(AnimationAssetCodec::SaveAnimationClip(clipPath.string(), clipDef), "Save trace clip failed");

        AnimationStudioPanel panel;
        Check(panel.OpenAsset(skelPath), "Open trace skeleton failed");
        panel.NewControllerDocument("TraceCtrl");
        SubStateMachineDefinition subLoco;
        subLoco.Id = "sub_loco"; subLoco.Name = "Locomotion";
        Check(panel.AddControllerSubStateMachine(subLoco), "Add Locomotion SubFSM failed");
        StateDefinition walk = MakeClipState("st_walk", "Walk", clipPath.string().c_str());
        walk.ParentSubMachineId = "sub_loco";
        Check(panel.AddControllerState(walk), "Add Walk state failed");
        subLoco.EntryStateId = "st_walk";
        Check(panel.UpdateControllerSubStateMachine(subLoco), "Update Locomotion EntryStateId failed");
        Check(panel.SetControllerEntryState("sub_loco"), "Set Entry sub_loco failed");

        panel.StepControllerPreview(1.0f / 60.0f);
        const ControllerLiveTelemetry tel = panel.GetControllerTelemetry();
        Check(tel.HasValidProgram, "Live trace controller must compile");
        Check(tel.ActiveHierarchyPath == "Root / Locomotion / Walk",
              "ActiveHierarchyPath must equal 'Root / Locomotion / Walk'");

        const NodeCanvasModel rootModel = panel.BuildControllerCanvasModel();
        bool sawActiveSub = false;
        for (const auto& n : rootModel.Nodes) {
            if ((n.ID & 0xF0000000ULL) == 0x40000000ULL && n.IsActive) {
                sawActiveSub = true;
            }
        }
        Check(sawActiveSub, "Root canvas must highlight active parent Sub-FSM container");

        std::filesystem::remove_all(scratch, ec);
    }

    void TestCrowdParityBenchmark(int actorCount, int frameCount) {
        std::cout << "[Test] TestCrowdParityBenchmark (actors=" << actorCount << ", frames=" << frameCount << ")\n";
        auto rig = BuildTestRig();
        const std::string rigSig = SkeletonDefinition::ComputeSignature(rig->GetBones());

        // Flat baseline controller
        AnimatorControllerDefinition flatDef;
        flatDef.Id = "ctrl_flat_bench";
        flatDef.Name = "FlatBench";
        flatDef.CompatibilitySignature = rigSig;
        flatDef.Parameters.push_back(MakeFloatParam("p_spd", "Speed", 0.0f));
        flatDef.States = {
            MakeClipState("st_idle", "Idle", "idle.kiteasset"),
            MakeClipState("st_walk", "Walk", "walk.kiteasset"),
            MakeClipState("st_fall", "Fall", "fall.kiteasset")
        };
        flatDef.EntryStateId = "st_idle";
        TransitionDefinition ft1; ft1.Id = "ft1"; ft1.FromState = "st_idle"; ft1.ToState = "st_walk";
        ft1.ConditionGroups.push_back(MakeFloatGreaterGroup("p_spd", 0.5f));
        TransitionDefinition ft2; ft2.Id = "ft2"; ft2.FromState = "st_walk"; ft2.ToState = "st_fall";
        ft2.ConditionGroups.push_back(MakeFloatGreaterGroup("p_spd", 5.0f));
        flatDef.Transitions = { ft1, ft2 };

        // Equivalent M59 hierarchical + alias + conduit controller
        AnimatorControllerDefinition m59Def = flatDef;
        m59Def.Id = "ctrl_m59_bench";
        m59Def.Name = "M59Bench";
        SubStateMachineDefinition subLoco; subLoco.Id = "sub_loco"; subLoco.Name = "Loco"; subLoco.EntryStateId = "st_idle";
        m59Def.SubStateMachines.push_back(subLoco);
        m59Def.States[0].ParentSubMachineId = "sub_loco";
        m59Def.States[1].ParentSubMachineId = "sub_loco";
        m59Def.EntryStateId = "sub_loco";
        StateAliasDefinition al; al.Id = "al_ground"; al.Name = "Ground"; al.MemberStateIds = { "st_walk" };
        m59Def.StateAliases.push_back(al);
        ConduitDefinition cd; cd.Id = "cd_air"; cd.Name = "AirGate";
        m59Def.Conduits.push_back(cd);
        TransitionDefinition mt2; mt2.Id = "mt2"; mt2.FromState = "al_ground"; mt2.ToState = "cd_air";
        TransitionDefinition mt3; mt3.Id = "mt3"; mt3.FromState = "cd_air"; mt3.ToState = "st_fall";
        mt3.ConditionGroups.push_back(MakeFloatGreaterGroup("p_spd", 5.0f));
        m59Def.Transitions = { ft1, mt2, mt3 };

        auto flatProg = CompiledControllerProgram::Compile(flatDef, rig, MakeClipMap(flatDef));
        auto m59Prog = CompiledControllerProgram::Compile(m59Def, rig, MakeClipMap(m59Def));
        Check(flatProg != nullptr && m59Prog != nullptr, "Benchmark controllers must compile");
        if (!flatProg || !m59Prog) return;
        Check(m59Prog->Ops.size() == flatProg->Ops.size(), "Flattened M59 controller must emit identical PoseVM op count");

        auto runBench = [&](const std::shared_ptr<const CompiledControllerProgram>& prog) -> double {
            std::vector<AnimatorInstanceState> crowd(static_cast<size_t>(actorCount));
            for (auto& inst : crowd) {
                inst.Initialize(prog);
                inst.SetFloat("Speed", 1.2f);
            }
            // Warmup tick
            for (auto& inst : crowd) inst.StepFixed(1.0f / 60.0f);
            const auto t0 = std::chrono::high_resolution_clock::now();
            for (int f = 0; f < frameCount; ++f) {
                for (auto& inst : crowd) inst.StepFixed(1.0f / 60.0f);
            }
            const auto t1 = std::chrono::high_resolution_clock::now();
            return std::chrono::duration<double, std::milli>(t1 - t0).count();
        };

        const double flatMs = runBench(flatProg);
        const double m59Ms = runBench(m59Prog);
        const double ratio = (flatMs > 1e-6) ? (m59Ms / flatMs) : 1.0;
        std::cout << "  [Bench] flat=" << flatMs << " ms, m59_flattened=" << m59Ms << " ms, ratio=" << ratio << "x\n";
    }

    void TestLyraHierarchicalShowcase(std::shared_ptr<const CompiledControllerProgram>& outLyraProg) {
        std::cout << "[Test] TestLyraHierarchicalShowcase\n";
        const std::filesystem::path contentDir = std::filesystem::current_path() / "Samples/LyraAniGym/Content";
        const std::filesystem::path skelPath = contentDir / "characters/Lyra_Manny/Lyra_Manny_Skeleton.kiteasset";
        const std::filesystem::path ctrlPath = contentDir / "characters/Lyra_Manny/Lyra_Manny_Controller.kiteasset";
        if (!std::filesystem::exists(ctrlPath) || !std::filesystem::exists(skelPath)) {
            std::cerr << "[FAIL] Lyra controller or skeleton missing at " << ctrlPath << "\n";
            ++g_Failures;
            return;
        }

        const std::filesystem::path prevAssetDir = FileSystem::GetAssetDirectory();
        FileSystem::SetAssetDirectory(contentDir);

        SkeletonDefinition skelDef;
        std::string err;
        Check(AnimationAssetCodec::LoadSkeleton(skelPath.string(), skelDef, &err), "Load Lyra_Manny_Skeleton failed");
        auto skel = BuildAnimationSkeleton(skelDef, &err);
        Check(skel != nullptr, "Build Lyra_Manny_Skeleton runtime failed");

        AnimatorControllerDefinition ctrlDef;
        Check(AnimationAssetCodec::LoadAnimatorController(ctrlPath.string(), ctrlDef, &err),
              "Load Lyra_Manny_Controller failed");
        if (!err.empty()) std::cerr << "  load err: " << err << "\n";

        Check(ctrlDef.SubStateMachines.size() == 7, "Lyra_Manny_Controller must define 7 SubStateMachines (Locomotion, Standing, TurnInPlace, IdleBreak, Crouching, CrouchTurnInPlace, InAir)");
        Check(ctrlDef.StateAliases.empty(), "Lyra_Manny_Controller must not keep redundant GroundedAlias island inside Locomotion");
        Check(ctrlDef.Conduits.size() == 4, "Lyra_Manny_Controller must define 4 Conduits (AirEntryGate, TurnEntryGate, IdleBreakGate, CrouchTurnGate)");
        Check(ctrlDef.Masks.size() == 2, "Lyra_Manny_Controller must define 2 AvatarMasks (NoRoot, UpperBody)");
        Check(ctrlDef.Layers.size() == 2, "Lyra_Manny_Controller must define 2 Layers (AimOffset, JumpRecoveryAdditive)");
        Check(ctrlDef.Actions.size() == 1, "Lyra_Manny_Controller must define 1 Action (JumpRecovery)");
        Check(ctrlDef.PoseGraphNodes.size() == 6 && ctrlDef.PoseGraphLinks.size() == 5,
              "Lyra_Manny_Controller must define 6 PoseGraphNodes and 5 PoseGraphLinks");
        Check(ctrlDef.LayerInterfaces.size() == 1,
              "Lyra_Manny_Controller must define 1 LayerInterface (ILyraWeaponLayer)");

        std::string compileDiag;
        auto sm = AnimationAssetCodec::CompileStateMachineFromDefinition(ctrlDef, skel, ctrlPath.string(), &compileDiag);
        Check(sm != nullptr && sm->GetCompiledProgram() != nullptr,
              "Lyra_Manny_Controller compile failed");
        if (!sm && !compileDiag.empty()) std::cerr << "  compile diag: " << compileDiag << "\n";

        if (sm && sm->GetCompiledProgram()) {
            const auto prog = sm->GetCompiledProgram();
            outLyraProg = prog;
            AnimatorInstanceState inst;
            inst.Initialize(prog);
            inst.StepFixed(1.0f / 60.0f);
            const int32_t sIdx = inst.GetCurrentStateIndex();
            Check(sIdx >= 0 && prog->States[static_cast<size_t>(sIdx)].HierarchyPath == "Root / Locomotion / Standing / Idle",
                  "Showcase initial HierarchyPath must be 'Root / Locomotion / Standing / Idle'");

            // Grounded -> Fall via Locomotion -> InAir (AirEntryGate)
            inst.SetBool("IsGrounded", false);
            inst.SetFloat("VerticalVelocity", -1.0f);
            inst.StepFixed(0.05f);
            inst.StepFixed(0.30f);
            const int32_t fIdx = inst.GetCurrentStateIndex();
            Check(fIdx >= 0 && prog->States[static_cast<size_t>(fIdx)].HierarchyPath == "Root / InAir / FallLoop",
                  "Showcase should transition Idle -> FallLoop via AirEntryGate");

            // Fall -> Land (check immediately on transition trigger before short Land clip exits)
            inst.SetBool("IsGrounded", true);
            inst.StepFixed(0.05f);
            const int32_t lIdx = inst.GetCurrentStateIndex();
            Check(lIdx >= 0 && prog->States[static_cast<size_t>(lIdx)].HierarchyPath == "Root / InAir / Land",
                  "Showcase should transition FallLoop -> Land");

            // Land -> Locomotion (recursive entry Standing -> Idle)
            for (int i = 0; i < 60; ++i) inst.StepFixed(1.0f / 30.0f);
            const int32_t rIdx = inst.GetCurrentStateIndex();
            Check(rIdx >= 0 && prog->States[static_cast<size_t>(rIdx)].HierarchyPath == "Root / Locomotion / Standing / Idle",
                  "Showcase should return Land -> Root / Locomotion / Standing / Idle");

            // Moving crouch -> CrouchCycle -> FallLoop via Locomotion -> InAir
            inst.SetBool("IsMoving", true);
            inst.SetBool("IsCrouching", true);
            inst.StepFixed(0.05f);
            inst.StepFixed(0.30f);
            const int32_t cIdx = inst.GetCurrentStateIndex();
            Check(cIdx >= 0 && prog->States[static_cast<size_t>(cIdx)].HierarchyPath == "Root / Locomotion / Crouching / CrouchCycle",
                  "Showcase should transition moving Standing -> CrouchCycle");
            inst.SetBool("IsGrounded", false);
            inst.SetFloat("VerticalVelocity", -1.0f);
            inst.StepFixed(0.05f);
            inst.StepFixed(0.30f);
            const int32_t cfIdx = inst.GetCurrentStateIndex();
            Check(cfIdx >= 0 && prog->States[static_cast<size_t>(cfIdx)].HierarchyPath == "Root / InAir / FallLoop",
                  "Showcase should transition CrouchCycle -> FallLoop via Locomotion -> InAir");

            // High-impulse jump arc: JumpStart -> JumpStartLoop -> JumpApex -> FallLoop
            AnimatorInstanceState jLoop;
            jLoop.Initialize(prog);
            jLoop.StepFixed(1.0f / 60.0f);
            jLoop.SetBool("IsGrounded", false);
            jLoop.SetFloat("VerticalVelocity", 6.0f);
            jLoop.StepFixed(0.05f);
            Check(jLoop.GetCurrentStateName() == "JumpStart", "High jump enters JumpStart");
            for (int i = 0; i < 12 && jLoop.GetCurrentStateName() == "JumpStart"; ++i) {
                jLoop.StepFixed(0.05f);
            }
            Check(jLoop.GetCurrentStateIndex() >= 0 &&
                  prog->States[static_cast<size_t>(jLoop.GetCurrentStateIndex())].HierarchyPath == "Root / InAir / JumpStartLoop",
                  "Sustained ascent enters Root / InAir / JumpStartLoop");
            jLoop.SetFloat("VerticalVelocity", 1.0f);
            jLoop.StepFixed(0.05f);
            Check(jLoop.GetCurrentStateName() == "JumpApex", "JumpStartLoop -> JumpApex when VerticalVelocity <= 2.0");

            // Wave 2 runtime checks: Standing Turn-in-Place (all 4 directions + interrupt)
            AnimatorInstanceState w2;
            w2.Initialize(prog);
            w2.StepFixed(1.0f / 60.0f);
            auto checkTurnStanding = [&](int32_t dir, const char* expectedPath, const char* label) {
                w2.SetInt("TurnInPlaceDir", dir);
                w2.StepFixed(0.05f);
                const int32_t tIdx = w2.GetCurrentStateIndex();
                Check(tIdx >= 0 && prog->States[static_cast<size_t>(tIdx)].HierarchyPath == expectedPath, label);
                w2.SetInt("TurnInPlaceDir", 0);
                for (int i = 0; i < 80 && w2.GetCurrentStateName() != "Idle"; ++i) {
                    w2.StepFixed(0.05f);
                }
                const std::string returnLabel = std::string(label) + " returns to Idle";
                Check(w2.GetCurrentStateName() == "Idle", returnLabel.c_str());
            };
            checkTurnStanding(-1, "Root / Locomotion / Standing / TurnInPlace / TurnLeft90", "Standing TurnLeft90");
            checkTurnStanding(1, "Root / Locomotion / Standing / TurnInPlace / TurnRight90", "Standing TurnRight90");
            checkTurnStanding(-2, "Root / Locomotion / Standing / TurnInPlace / TurnLeft180", "Standing TurnLeft180");
            checkTurnStanding(2, "Root / Locomotion / Standing / TurnInPlace / TurnRight180", "Standing TurnRight180");

            // Standing Turn interrupt by IsMoving
            w2.SetInt("TurnInPlaceDir", -1);
            w2.StepFixed(0.05f);
            w2.SetInt("TurnInPlaceDir", 0);
            w2.SetBool("IsMoving", true);
            w2.StepFixed(0.05f);
            Check(w2.GetCurrentStateName() == "Start", "IsMoving=true interrupts Standing TurnInPlace -> Start");
            w2.SetBool("IsMoving", false);
            for (int i = 0; i < 80 && w2.GetCurrentStateName() != "Idle"; ++i) w2.StepFixed(0.05f);

            // Idle Breaks (Fidget & Scan + interrupts)
            w2.SetInt("IdleBreakIndex", 1);
            w2.StepFixed(0.05f);
            Check(w2.GetCurrentStateIndex() >= 0 &&
                  prog->States[static_cast<size_t>(w2.GetCurrentStateIndex())].HierarchyPath ==
                  "Root / Locomotion / Standing / IdleBreak / IdleBreakFidget",
                  "IdleBreakFidget path matches");
            w2.SetInt("IdleBreakIndex", 0);
            w2.SetInt("TurnInPlaceDir", 1);
            w2.StepFixed(0.05f);
            Check(w2.GetCurrentStateName() == "TurnRight90", "TurnInPlaceDir=1 interrupts IdleBreakFidget -> TurnRight90");
            w2.SetInt("TurnInPlaceDir", 0);
            for (int i = 0; i < 80 && w2.GetCurrentStateName() != "Idle"; ++i) w2.StepFixed(0.05f);

            w2.SetInt("IdleBreakIndex", 2);
            w2.StepFixed(0.05f);
            Check(w2.GetCurrentStateIndex() >= 0 &&
                  prog->States[static_cast<size_t>(w2.GetCurrentStateIndex())].HierarchyPath ==
                  "Root / Locomotion / Standing / IdleBreak / IdleBreakScan",
                  "IdleBreakScan path matches");
            w2.SetInt("IdleBreakIndex", 0);
            w2.SetBool("IsMoving", true);
            w2.StepFixed(0.05f);
            Check(w2.GetCurrentStateName() == "Start", "IsMoving=true interrupts IdleBreakScan -> Start");

            // Crouch Turn-in-Place (Left90, Right180 -> CrouchIdle, + movement interrupt -> CrouchStart)
            w2.SetBool("IsCrouching", true);
            w2.StepFixed(0.05f);
            for (int i = 0; i < 40 && w2.GetCurrentStateName() != "CrouchCycle" && w2.GetCurrentStateName() != "CrouchIdle"; ++i) w2.StepFixed(0.05f);
            w2.SetBool("IsMoving", false);
            w2.StepFixed(0.05f);
            for (int i = 0; i < 60 && w2.GetCurrentStateName() != "CrouchIdle"; ++i) w2.StepFixed(0.05f);
            Check(w2.GetCurrentStateName() == "CrouchIdle", "Settles in CrouchIdle before CrouchTurnInPlace");
            w2.SetInt("TurnInPlaceDir", -1);
            w2.StepFixed(0.05f);
            Check(w2.GetCurrentStateIndex() >= 0 &&
                  prog->States[static_cast<size_t>(w2.GetCurrentStateIndex())].HierarchyPath ==
                  "Root / Locomotion / Crouching / CrouchTurnInPlace / CrouchTurnLeft90",
                  "CrouchTurnLeft90 path matches");
            w2.SetInt("TurnInPlaceDir", 0);
            for (int i = 0; i < 80 && w2.GetCurrentStateName() != "CrouchIdle"; ++i) w2.StepFixed(0.05f);
            Check(w2.GetCurrentStateName() == "CrouchIdle", "CrouchTurnLeft90 returns to CrouchIdle");

            w2.SetInt("TurnInPlaceDir", 2);
            w2.StepFixed(0.05f);
            Check(w2.GetCurrentStateIndex() >= 0 &&
                  prog->States[static_cast<size_t>(w2.GetCurrentStateIndex())].HierarchyPath ==
                  "Root / Locomotion / Crouching / CrouchTurnInPlace / CrouchTurnRight180",
                  "CrouchTurnRight180 path matches");
            w2.SetInt("TurnInPlaceDir", 0);
            w2.SetBool("IsMoving", true);
            w2.StepFixed(0.05f);
            Check(w2.GetCurrentStateName() == "CrouchStart", "IsMoving=true interrupts CrouchTurnRight180 -> CrouchStart");

            // Action-only Additive Layer regression test: JumpRecovery layers delta over Cycle (does not override or move root)
            w2.SetBool("IsCrouching", false);
            w2.SetFloat("ForwardSpeed", 6.0f);
            w2.SetFloat("StrafeSpeed", 0.0f);
            for (int i = 0; i < 40 && w2.GetCurrentStateName() != "Cycle"; ++i) w2.StepFixed(0.05f);
            Check(w2.GetCurrentStateName() == "Cycle", "Reaches Cycle for JumpRecovery additive test");

            AnimatorStateSnapshot snapCycle;
            w2.CaptureSnapshot(snapCycle);
            AnimatorInstanceState baseInst;
            baseInst.Initialize(prog);
            baseInst.RestoreSnapshot(snapCycle, false, 0.0f);
            AnimatorInstanceState scaledInst;
            scaledInst.Initialize(prog);
            scaledInst.RestoreSnapshot(snapCycle, false, 0.0f);

            w2.SetFloat("LandRecoveryAlpha", 1.0f);
            scaledInst.SetFloat("LandRecoveryAlpha", 0.20f);
            const ActionCommandResult actRes = w2.TriggerAction("JumpRecovery");
            const ActionCommandResult scaledRes = scaledInst.TriggerAction("JumpRecovery");
            Check(actRes.Status == ActionCommandStatus::Accepted, "TriggerAction('JumpRecovery') must be Accepted");
            Check(scaledRes.Status == ActionCommandStatus::Accepted, "Scaled TriggerAction('JumpRecovery') must be Accepted");
            Check(w2.IsActionActive(), "JumpRecovery action must be active immediately after trigger");

            for (int i = 0; i < 6; ++i) {
                w2.StepFixed(0.04f);
                scaledInst.StepFixed(0.04f);
                baseInst.StepFixed(0.04f);
            }
            const int rootIdx = skel->FindBoneIndex("root");
            const int pelvisIdx = skel->FindBoneIndex("pelvis");
            const int spineIdx = skel->FindBoneIndex("spine_01");
            Check(rootIdx >= 0 && pelvisIdx >= 0 && spineIdx >= 0, "Skeleton has root/pelvis/spine_01 bones");
            if (rootIdx >= 0 && pelvisIdx >= 0 && spineIdx >= 0) {
                const auto& addPose = w2.GetCurrentPose();
                const auto& scaledPose = scaledInst.GetCurrentPose();
                const auto& basePose = baseInst.GetCurrentPose();
                const float rootDelta = glm::length(addPose.Transforms[static_cast<size_t>(rootIdx)].Translation -
                                                    basePose.Transforms[static_cast<size_t>(rootIdx)].Translation);
                const float pelvisDelta = glm::length(addPose.Transforms[static_cast<size_t>(pelvisIdx)].Translation -
                                                      basePose.Transforms[static_cast<size_t>(pelvisIdx)].Translation);
                const float scaledPelvisDelta = glm::length(scaledPose.Transforms[static_cast<size_t>(pelvisIdx)].Translation -
                                                            basePose.Transforms[static_cast<size_t>(pelvisIdx)].Translation);
                const float spineDot = std::abs(glm::dot(addPose.Transforms[static_cast<size_t>(spineIdx)].Rotation,
                                                         basePose.Transforms[static_cast<size_t>(spineIdx)].Rotation));
                Check(rootDelta < 1e-3f, "NoRoot AvatarMask keeps baked Jump_RecoveryAdditive root translation out of base pose");
                Check(pelvisDelta > 0.5f || spineDot < 0.999f,
                      "Action-only Additive layer visibly applies JumpRecovery delta over Cycle");
                Check(pelvisDelta > 0.1f && scaledPelvisDelta < pelvisDelta * 0.35f,
                      "LandRecoveryAlpha WeightParameter scales action-only additive layer delta");
            }
            // Confirm it is additive (not overriding Cycle into JumpRecovery's absolute pelvis position)
            if (const auto* recAct = ctrlDef.FindAction("JumpRecovery")) {
                AnimationClipDefinition recClipDef;
                std::string clipErr;
                if (AnimationAssetCodec::LoadAnimationClip((contentDir / recAct->ClipRef).string(), recClipDef, &clipErr)) {
                    // Wait until action ends cleanly
                    for (int i = 0; i < 40 && w2.IsActionActive(); ++i) {
                        w2.StepFixed(0.05f);
                    }
                    Check(!w2.IsActionActive(), "JumpRecovery additive action completes and deactivates cleanly");
                }
            }

            // AimOffset 2D BlendSpace Additive Layer codec round-trip + runtime mask & identity tests
            {
                const auto* aoLayer = ctrlDef.FindLayer("layer-lyra-aim-offset");
                Check(aoLayer != nullptr, "Lyra_Manny_Controller must define layer-lyra-aim-offset");
                if (aoLayer) {
                    Check(aoLayer->Mode == AnimationLayerMode::Additive, "AimOffset layer must be Additive");
                    Check(aoLayer->BlendParameterX == "AimYaw" && aoLayer->BlendParameterY == "AimPitch",
                          "AimOffset layer must bind AimYaw x AimPitch");
                    Check(aoLayer->BlendPoints.size() == 15u, "AimOffset layer must contain 15 BlendPoints (5x3 grid)");
                }

                // Codec round-trip verification
                const std::filesystem::path rtPath = std::filesystem::temp_directory_path() / "kite_m59_ao_roundtrip.kiteasset";
                std::string rtErr;
                Check(AnimationAssetCodec::SaveAnimatorController(rtPath.string(), ctrlDef, &rtErr),
                      "SaveAnimatorController round-trip with AimOffset layer failed");
                AnimatorControllerDefinition rtDef;
                Check(AnimationAssetCodec::LoadAnimatorController(rtPath.string(), rtDef, &rtErr),
                      "LoadAnimatorController round-trip with AimOffset layer failed");
                std::error_code ec;
                std::filesystem::remove(rtPath, ec);
                if (const auto* rtLayer = rtDef.FindLayer("layer-lyra-aim-offset")) {
                    Check(rtLayer->BlendParameterX == "AimYaw" && rtLayer->BlendParameterY == "AimPitch" &&
                          rtLayer->BlendPoints.size() == 15u,
                          "AimOffset codec round-trip preserves BlendParameterX/Y and all 15 BlendPoints");
                } else {
                    Check(false, "AimOffset layer missing after codec round-trip");
                }

                auto evalAimPose = [&](float yawDeg, float pitchDeg, float alpha) -> AnimationPose {
                    AnimatorInstanceState aoInst;
                    aoInst.Initialize(prog);
                    aoInst.SetFloat("AimYaw", yawDeg);
                    aoInst.SetFloat("AimPitch", pitchDeg);
                    aoInst.SetFloat("AimOffsetAlpha", alpha);
                    for (int i = 0; i < 30; ++i) {
                        aoInst.StepFixed(0.05f);
                    }
                    return aoInst.GetCurrentPose();
                };

                const AnimationPose poseOff = evalAimPose(0.0f, 0.0f, 0.0f);
                const AnimationPose poseCenter = evalAimPose(0.0f, 0.0f, 1.0f);
                const AnimationPose poseYawLeft = evalAimPose(-90.0f, 0.0f, 1.0f);
                const AnimationPose poseYawRight = evalAimPose(90.0f, 0.0f, 1.0f);
                const AnimationPose posePitchUp = evalAimPose(0.0f, 90.0f, 1.0f);
                const AnimationPose posePitchDown = evalAimPose(0.0f, -90.0f, 1.0f);
                const AnimationPose poseDiag = evalAimPose(45.0f, 45.0f, 1.0f);
                const AnimationPose poseMuted = evalAimPose(90.0f, 0.0f, 0.0f);

                const int rootIdx = skel->FindBoneIndex("root");
                const int pelvisIdx = skel->FindBoneIndex("pelvis");
                const int thighLIdx = skel->FindBoneIndex("thigh_l");
                const int thighRIdx = skel->FindBoneIndex("thigh_r");
                const int spineIdx = skel->FindBoneIndex("spine_01");
                const int headIdx = skel->FindBoneIndex("head");

                if (rootIdx >= 0 && pelvisIdx >= 0 && thighLIdx >= 0 && thighRIdx >= 0 && spineIdx >= 0 && headIdx >= 0) {
                    auto quatAbsDot = [](const AnimationPose& a, const AnimationPose& b, int idx) {
                        return std::abs(glm::dot(glm::normalize(a.Transforms[static_cast<size_t>(idx)].Rotation),
                                                 glm::normalize(b.Transforms[static_cast<size_t>(idx)].Rotation)));
                    };
                    auto posDist = [](const AnimationPose& a, const AnimationPose& b, int idx) {
                        return glm::length(a.Transforms[static_cast<size_t>(idx)].Translation -
                                           b.Transforms[static_cast<size_t>(idx)].Translation);
                    };
                    auto computeModelRot = [&](const AnimationPose& pose, int idx) {
                        glm::quat q(1.0f, 0.0f, 0.0f, 0.0f);
                        const auto& bones = skel->GetBones();
                        for (int cur = idx; cur >= 0 && static_cast<size_t>(cur) < bones.size(); cur = bones[static_cast<size_t>(cur)].ParentID) {
                            q = glm::normalize(pose.Transforms[static_cast<size_t>(cur)].Rotation) * q;
                        }
                        return glm::normalize(q);
                    };
                    auto headDeltaFwd = [&](const AnimationPose& pose) {
                        const glm::quat q0 = computeModelRot(poseCenter, headIdx);
                        const glm::quat q1 = computeModelRot(pose, headIdx);
                        const glm::quat qd = glm::normalize(q1 * glm::inverse(q0));
                        return qd * glm::vec3(0.0f, 0.0f, 1.0f);
                    };

                    const glm::vec3 dLeft = headDeltaFwd(poseYawLeft);
                    const glm::vec3 dRight = headDeltaFwd(poseYawRight);
                    const glm::vec3 dUp = headDeltaFwd(posePitchUp);
                    const glm::vec3 dDown = headDeltaFwd(posePitchDown);
                    const glm::vec3 dDiag = headDeltaFwd(poseDiag);

                    Check(quatAbsDot(poseOff, poseCenter, headIdx) > 0.9999f &&
                          quatAbsDot(poseOff, poseCenter, spineIdx) > 0.9999f,
                          "AimOffset (0,0) matches reference pose (identity additive delta)");
                    Check(dLeft.x > 0.5f, "AimOffset (-90,0) rotates head model-space LEFT (+X)");
                    Check(dRight.x < -0.5f, "AimOffset (+90,0) rotates head model-space RIGHT (-X)");
                    Check(dUp.y > 0.5f, "AimOffset (0,+90) tilts head model-space UP (+Y)");
                    Check(dDown.y < -0.5f, "AimOffset (0,-90) tilts head model-space DOWN (-Y)");
                    std::cout << "  [AO] dLeft=(" << dLeft.x << "," << dLeft.y << "," << dLeft.z << ")"
                              << " dRight=(" << dRight.x << "," << dRight.y << "," << dRight.z << ")"
                              << " dUp=(" << dUp.x << "," << dUp.y << "," << dUp.z << ")"
                              << " dDown=(" << dDown.x << "," << dDown.y << "," << dDown.z << ")"
                              << " dDiag=(" << dDiag.x << "," << dDiag.y << "," << dDiag.z << ")\n";
                    Check(dDiag.x < -0.20f && dDiag.y > 0.20f,
                          "AimOffset (+45,+45) interpolates smoothly RIGHT+UP across 5x3 Delaunay grid");
                    Check(std::abs(glm::dot(computeModelRot(poseOff, headIdx), computeModelRot(poseMuted, headIdx))) > 0.9999f,
                          "AimOffsetAlpha=0 restores base pose identically");

                    for (int lowerIdx : { rootIdx, pelvisIdx, thighLIdx, thighRIdx }) {
                        Check(quatAbsDot(poseCenter, poseYawRight, lowerIdx) > 0.99999f &&
                              posDist(poseCenter, poseYawRight, lowerIdx) < 1e-4f,
                              "UpperBody mask leaves lower-body/root bone untouched during AimOffset yaw");
                        Check(quatAbsDot(poseCenter, posePitchUp, lowerIdx) > 0.99999f &&
                              posDist(poseCenter, posePitchUp, lowerIdx) < 1e-4f,
                              "UpperBody mask leaves lower-body/root bone untouched during AimOffset pitch");
                    }
                }
            }

            // Pistol Linked Layer + Pistol AimOffset + UpperBody Combat Montages showcase test
            {
                const std::filesystem::path pistolCtrlPath = contentDir / "characters/Lyra_Manny/Lyra_Manny_Pistol_Layer.kiteasset";
                AnimatorControllerDefinition pistolDef;
                std::string pErr;
                Check(AnimationAssetCodec::LoadAnimatorController(pistolCtrlPath.string(), pistolDef, &pErr),
                      "Load Lyra_Manny_Pistol_Layer failed");
                Check(pistolDef.ImplementsInterfaceName == "ILyraWeaponLayer",
                      "Lyra_Manny_Pistol_Layer implements ILyraWeaponLayer");
                auto pistolSm = AnimationAssetCodec::CompileStateMachineFromDefinition(
                    pistolDef, skel, pistolCtrlPath.string(), &pErr);
                Check(pistolSm != nullptr && pistolSm->GetCompiledProgram() != nullptr,
                      "Lyra_Manny_Pistol_Layer compile failed");
                if (!pistolSm && !pErr.empty()) std::cerr << "  pistol compile err: " << pErr << "\n";

                const int handRIdx = skel->FindBoneIndex("hand_r");
                const int upperArmRIdx = skel->FindBoneIndex("upperarm_r");
                const int rootIdx = skel->FindBoneIndex("root");
                const int pelvisIdx = skel->FindBoneIndex("pelvis");
                const int thighLIdx = skel->FindBoneIndex("thigh_l");
                const int thighRIdx = skel->FindBoneIndex("thigh_r");
                const int headIdx = skel->FindBoneIndex("head");

                if (pistolSm && pistolSm->GetCompiledProgram() && handRIdx >= 0 && upperArmRIdx >= 0 &&
                    rootIdx >= 0 && pelvisIdx >= 0 && thighLIdx >= 0 && thighRIdx >= 0 && headIdx >= 0) {
                    auto quatAbsDot = [](const AnimationPose& a, const AnimationPose& b, int idx) {
                        return std::abs(glm::dot(glm::normalize(a.Transforms[static_cast<size_t>(idx)].Rotation),
                                                 glm::normalize(b.Transforms[static_cast<size_t>(idx)].Rotation)));
                    };
                    auto computeModelRot = [&](const AnimationPose& pose, int idx) {
                        glm::quat q(1.0f, 0.0f, 0.0f, 0.0f);
                        const auto& bones = skel->GetBones();
                        for (int cur = idx; cur >= 0 && static_cast<size_t>(cur) < bones.size(); cur = bones[static_cast<size_t>(cur)].ParentID) {
                            q = glm::normalize(pose.Transforms[static_cast<size_t>(cur)].Rotation) * q;
                        }
                        return glm::normalize(q);
                    };

                    AnimatorInstanceState pInst;
                    pInst.Initialize(prog);
                    for (int i = 0; i < 6; ++i) pInst.StepFixed(1.0f / 60.0f);
                    const AnimationPose unarmedIdle = pInst.GetCurrentPose();

                    std::string linkDiag;
                    Check(pInst.LinkLayerProgram("WeaponLocomotion", pistolSm->GetCompiledProgram(), 0.18f, &linkDiag),
                          "LinkLayerProgram(WeaponLocomotion, Pistol) failed");
                    Check(pInst.IsLayerLinked("WeaponLocomotion"), "IsLayerLinked(WeaponLocomotion) must be true");
                    pInst.StepFixed(1.0f / 60.0f);
                    const AnimationPose swapMid = pInst.GetCurrentPose();
                    for (int i = 0; i < 30; ++i) pInst.StepFixed(1.0f / 60.0f);
                    const AnimationPose pistolIdle = pInst.GetCurrentPose();

                    const float midToUnarmed = quatAbsDot(swapMid, unarmedIdle, upperArmRIdx);
                    const float pistolToUnarmed = quatAbsDot(pistolIdle, unarmedIdle, upperArmRIdx);
                    Check(pistolToUnarmed < 0.99f, "Pistol linked layer visibly changes upperarm_r stance vs Unarmed");
                    Check(midToUnarmed > pistolToUnarmed, "First-link inertialization transitions smoothly from Unarmed to Pistol");

                    // Pistol AimOffset yaw/pitch check + lower-body mask check
                    auto evalPistolAO = [&](float yawDeg, float pitchDeg) -> AnimationPose {
                        AnimatorInstanceState aoInst;
                        aoInst.Initialize(prog);
                        aoInst.LinkLayerProgram("WeaponLocomotion", pistolSm->GetCompiledProgram(), 0.0f, nullptr);
                        aoInst.SetBool("IsADS", true);
                        aoInst.SetFloat("AimYaw", yawDeg);
                        aoInst.SetFloat("AimPitch", pitchDeg);
                        aoInst.SetFloat("AimOffsetAlpha", 1.0f);
                        for (int i = 0; i < 30; ++i) aoInst.StepFixed(0.05f);
                        return aoInst.GetCurrentPose();
                    };
                    const AnimationPose pCenter = evalPistolAO(0.0f, 0.0f);
                    const AnimationPose pLeft = evalPistolAO(-90.0f, 0.0f);
                    const AnimationPose pRight = evalPistolAO(90.0f, 0.0f);
                    const AnimationPose pUp = evalPistolAO(0.0f, 90.0f);
                    const AnimationPose pDown = evalPistolAO(0.0f, -90.0f);
                    auto headDelta = [&](const AnimationPose& p) {
                        const glm::quat qd = glm::normalize(computeModelRot(p, headIdx) * glm::inverse(computeModelRot(pCenter, headIdx)));
                        return qd * glm::vec3(0.0f, 0.0f, 1.0f);
                    };
                    Check(headDelta(pLeft).x > 0.5f && headDelta(pRight).x < -0.5f &&
                          headDelta(pUp).y > 0.5f && headDelta(pDown).y < -0.5f,
                          "Pistol AimOffset rotates head LEFT/RIGHT/UP/DOWN cleanly");
                    for (int lowerIdx : { rootIdx, pelvisIdx, thighLIdx, thighRIdx }) {
                        Check(quatAbsDot(pCenter, pRight, lowerIdx) > 0.99999f,
                              "Pistol AimOffset UpperBody mask preserves lower-body/root bone");
                    }

                    // Load & build all 5 combat montages and verify Reload plays on UpperBodySlot during Jog
                    const char* mtgFiles[] = {
                        "characters/Lyra_Manny/montages/MTG_Pistol_Fire.kiteasset",
                        "characters/Lyra_Manny/montages/MTG_Pistol_Reload.kiteasset",
                        "characters/Lyra_Manny/montages/MTG_Pistol_Equip.kiteasset",
                        "characters/Lyra_Manny/montages/MTG_Pistol_Melee.kiteasset",
                        "characters/Lyra_Manny/montages/MTG_HitReact_Front.kiteasset"
                    };
                    std::shared_ptr<CompiledMontage> reloadMtg;
                    for (const char* mf : mtgFiles) {
                        const std::filesystem::path mp = contentDir / mf;
                        AnimationMontageDefinition mDef;
                        std::string mErr;
                        Check(AnimationAssetCodec::LoadAnimationMontage(mp.string(), mDef, &mErr), mf);
                        auto mClip = LoadAnimationClipResource(mDef.ClipRef, skel, mp.string(), &mErr);
                        Check(mClip != nullptr, "Montage clip loaded");
                        std::shared_ptr<CompiledMontage> cm;
                        Check(mClip && CompiledMontage::BuildFromDefinition(mDef, *skel, mClip, cm, &mErr) && cm != nullptr,
                              "CompiledMontage::BuildFromDefinition failed");
                        if (std::string(mf).find("Reload") != std::string::npos) reloadMtg = cm;
                    }

                    if (reloadMtg) {
                        AnimatorInstanceState jogBase;
                        jogBase.Initialize(prog);
                        jogBase.LinkLayerProgram("WeaponLocomotion", pistolSm->GetCompiledProgram(), 0.0f, nullptr);
                        jogBase.SetFloat("ForwardSpeed", 6.0f);
                        jogBase.SetBool("IsMoving", true);

                        AnimatorInstanceState jogReload;
                        jogReload.Initialize(prog);
                        jogReload.LinkLayerProgram("WeaponLocomotion", pistolSm->GetCompiledProgram(), 0.0f, nullptr);
                        jogReload.SetFloat("ForwardSpeed", 6.0f);
                        jogReload.SetBool("IsMoving", true);

                        for (int i = 0; i < 20; ++i) {
                            jogBase.StepFixed(1.0f / 60.0f);
                            jogReload.StepFixed(1.0f / 60.0f);
                        }
                        const ActionCommandResult mRes = jogReload.MontagePlay(reloadMtg);
                        const uint64_t h = mRes.PlaybackHandle;
                        Check(mRes.Status == ActionCommandStatus::Accepted && h != 0 && jogReload.IsMontageActive(h),
                              "MontagePlay(MTG_Pistol_Reload) active");
                        for (int i = 0; i < 18; ++i) {
                            jogBase.StepFixed(1.0f / 60.0f);
                            jogReload.StepFixed(1.0f / 60.0f);
                        }
                        Check(quatAbsDot(jogBase.GetCurrentPose(), jogReload.GetCurrentPose(), handRIdx) < 0.98f,
                              "MTG_Pistol_Reload montage visibly drives hand_r over Jog");
                        for (int lowerIdx : { pelvisIdx, thighLIdx, thighRIdx }) {
                            Check(quatAbsDot(jogBase.GetCurrentPose(), jogReload.GetCurrentPose(), lowerIdx) > 0.99999f,
                                  "UpperBodySlot mask preserves lower-body Jog pose during Reload montage");
                        }
                    }

                    // Unlink returns cleanly to Unarmed pose
                    Check(pInst.UnlinkLayerProgram("WeaponLocomotion", 0.18f), "UnlinkLayerProgram(WeaponLocomotion) succeeds");
                    for (int i = 0; i < 25; ++i) pInst.StepFixed(1.0f / 60.0f);
                    Check(!pInst.IsLayerLinked("WeaponLocomotion"), "WeaponLocomotion unlinked after blend-out");
                    Check(quatAbsDot(pInst.GetCurrentPose(), unarmedIdle, upperArmRIdx) > 0.98f,
                          "Unlinking Pistol layer returns smoothly to Unarmed stance");
                }
            }
        }

        // Verify canvas cross-scope projection, subtitles, and (Up) Root portals on the showcase
        {
            AnimationStudioPanel panel;
            std::string openErr;
            Check(panel.OpenAsset(ctrlPath, &openErr), "AnimationStudioPanel failed to open showcase controller");

            const NodeCanvasModel rootModel = panel.BuildControllerCanvasModel();
            Check(rootModel.Nodes.size() == 2, "Showcase Root canvas should show Locomotion [Entry] and InAir (no unused AnyState)");
            Check(rootModel.Wires.size() == 3, "Showcase Root canvas should show Locomotion -> InAir and InAir -> Locomotion (x2) projected wires");
            for (const auto& n : rootModel.Nodes) {
                Check(!n.Subtitle.empty(), "Every Showcase Root node must have a non-empty Subtitle");
            }
            uint64_t locoNid = 0, inAirNid = 0;
            for (const auto& n : rootModel.Nodes) {
                if (n.Title.find("Locomotion") != std::string::npos) locoNid = n.ID;
                if (n.Title.find("InAir") != std::string::npos) inAirNid = n.ID;
            }
            bool hasLocoToAir = false, hasAirToLoco = false;
            for (const auto& w : rootModel.Wires) {
                if (w.FromNodeID == locoNid && w.ToNodeID == inAirNid) {
                    hasLocoToAir = true;
                    Check(w.Label == "!IsGrounded", "Showcase Root Locomotion -> InAir wire should be labeled '!IsGrounded'");
                }
                if (w.FromNodeID == inAirNid && w.ToNodeID == locoNid) hasAirToLoco = true;
            }
            Check(hasLocoToAir && hasAirToLoco, "Showcase Root wires must project Locomotion -> InAir and InAir -> Locomotion");

            Check(panel.EnterSubStateMachine("sub-lyra-locomotion"), "Enter Locomotion Sub-FSM failed");
            const NodeCanvasModel locoModel = panel.BuildControllerCanvasModel();
            bool hasStandingSub = false, hasCrouchEntry = false, hasCrouching = false, hasCrouchExit = false, hasLocoExit = false, hasLocoAny = false;
            for (const auto& n : locoModel.Nodes) {
                if (n.Title == "Standing [Entry]") hasStandingSub = true;
                if (n.Title == "CrouchEntry") hasCrouchEntry = true;
                if (n.Title == "Crouching") hasCrouching = true;
                if (n.Title == "CrouchExit") hasCrouchExit = true;
                if (n.ID == 3ULL) hasLocoExit = true;
                if (n.ID == 1ULL) hasLocoAny = true;
            }
            Check(hasStandingSub && hasCrouchEntry && hasCrouching && hasCrouchExit && !hasLocoExit && !hasLocoAny && locoModel.Nodes.size() == 5,
                  "Locomotion canvas must show Standing [Entry], CrouchEntry, Crouching, CrouchExit + entry portal (5 nodes)");

            Check(panel.EnterSubStateMachine("sub-lyra-crouching"), "Enter Crouching Sub-FSM failed");
            const NodeCanvasModel crouchModel = panel.BuildControllerCanvasModel();
            bool hasCIdle = false, hasCStart = false, hasCCycle = false, hasCStop = false, hasCPivot = false, hasCTurn = false;
            for (const auto& n : crouchModel.Nodes) {
                if (n.Title == "CrouchIdle [Entry]") hasCIdle = true;
                if (n.Title == "CrouchStart") hasCStart = true;
                if (n.Title == "CrouchCycle") hasCCycle = true;
                if (n.Title == "CrouchStop") hasCStop = true;
                if (n.Title == "CrouchPivot") hasCPivot = true;
                if (n.Title == "CrouchTurnInPlace") hasCTurn = true;
            }
            Check(hasCIdle && hasCStart && hasCCycle && hasCStop && hasCPivot && hasCTurn && crouchModel.Nodes.size() == 7,
                  "Crouching canvas must show CrouchIdle [Entry], CrouchStart, CrouchCycle, CrouchStop, CrouchPivot, CrouchTurnInPlace + entry portal (7 nodes)");
            Check(panel.ExitToParentSubStateMachine(), "Exit Crouching back to Locomotion failed");

            Check(panel.EnterSubStateMachine("sub-lyra-standing"), "Enter Standing Sub-FSM failed");
            const NodeCanvasModel standModel = panel.BuildControllerCanvasModel();
            bool hasIdle = false, hasStart = false, hasCycle = false, hasStop = false, hasPivot = false, hasTurn = false, hasBreak = false;
            for (const auto& n : standModel.Nodes) {
                if (n.Title == "Idle [Entry]") hasIdle = true;
                if (n.Title == "Start") hasStart = true;
                if (n.Title == "Cycle") hasCycle = true;
                if (n.Title == "Stop") hasStop = true;
                if (n.Title == "Pivot") hasPivot = true;
                if (n.Title == "TurnInPlace") hasTurn = true;
                if (n.Title == "IdleBreak") hasBreak = true;
            }
            Check(hasIdle && hasStart && hasCycle && hasStop && hasPivot && hasTurn && hasBreak && standModel.Nodes.size() == 8,
                  "Standing canvas must show Idle [Entry], Start, Cycle, Stop, Pivot, TurnInPlace, IdleBreak + entry portal (8 nodes)");

            Check(panel.EnterSubStateMachine("sub-lyra-inair"), "Enter InAir Sub-FSM failed");
            const NodeCanvasModel airModel = panel.BuildControllerCanvasModel();
            bool hasAirGate = false, hasJump = false, hasJumpLoop = false, hasApex = false, hasFall = false, hasLand = false, hasAirExit = false, hasAirAny = false;
            for (const auto& n : airModel.Nodes) {
                if (n.Title == "AirEntryGate [Entry]" && n.Subtitle.find("!IsGrounded") != std::string::npos) hasAirGate = true;
                if (n.Title == "JumpStart") hasJump = true;
                if (n.Title == "JumpStartLoop") hasJumpLoop = true;
                if (n.Title == "JumpApex") hasApex = true;
                if (n.Title == "FallLoop") hasFall = true;
                if (n.Title == "Land") hasLand = true;
                if (n.ID == 3ULL && n.Title == "(Up) Root") hasAirExit = true;
                if (n.ID == 1ULL) hasAirAny = true;
            }
            Check(hasAirGate && hasJump && hasJumpLoop && hasApex && hasFall && hasLand && hasAirExit && !hasAirAny && airModel.Nodes.size() == 7,
                  "InAir canvas must show AirEntryGate [Entry] (!IsGrounded), JumpStart, JumpStartLoop, JumpApex, FallLoop, Land, and (Up) Root (no unused AnyState)");
            Check(airModel.Wires.size() == 12, "InAir canvas must show 12 wires (including JumpStartLoop transitions and Land->Exit moving interrupt)");
        }

        // Verify 0 A011–A014 linter diagnostics on the showcase
        const std::filesystem::path scratch = std::filesystem::temp_directory_path() / "kite_m59_showcase_lint";
        std::error_code ec;
        std::filesystem::remove_all(scratch, ec);
        std::filesystem::create_directories(scratch / "assets");
        std::filesystem::copy_file(ctrlPath, scratch / "assets/Showcase.kiteasset", std::filesystem::copy_options::overwrite_existing);
        FileSystem::WriteTextFile((scratch / "assets/Start.kitescene").string(),
            "Scene: Main\n"
            "Entities:\n"
            "  - Entity: 1\n"
            "    TagComponent:\n      Tag: Actor\n"
            "    TransformComponent:\n      Translation: [0, 0, 0]\n      Rotation: [1, 0, 0, 0]\n      Scale: [1, 1, 1]\n"
            "    AnimatorComponent:\n      ControllerPath: Showcase.kiteasset\n");
        FileSystem::WriteTextFile((scratch / "Project.kiteproj").string(),
            "Project:\n  SchemaVersion: 2\n  Name: M59ShowcaseLint\n  StartScene: Start.kitescene\n  AssetDirectory: assets\n");
        const AssetLintReport lintRep = AssetLinter::LintProject(scratch / "Project.kiteproj");
        bool anyM59Lint = false;
        for (const auto& d : lintRep.Diagnostics) {
            if (d.Code == "A011" || d.Code == "A012" || d.Code == "A013" || d.Code == "A014") {
                std::cerr << "  [Lint " << d.Code << "] " << d.Message << "\n";
                anyM59Lint = true;
            }
        }
        Check(!anyM59Lint, "Lyra_Manny_Controller must have 0 A011-A014 linter diagnostics");
        std::filesystem::remove_all(scratch, ec);

        FileSystem::SetAssetDirectory(prevAssetDir);
    }

    void TestDistanceMatchingRuntimeAndLyra(const std::shared_ptr<const CompiledControllerProgram>& precompiledLyraProg) {
        std::cout << "[Test] TestDistanceMatchingRuntimeAndLyra\n";

        // 1. Analytic stopping distance helper
        Check(std::abs(DistanceMatching::ComputeStoppingDistance(3.0f, 35.0f) - (9.0f / 70.0f)) < 1e-5f,
              "ComputeStoppingDistance(3, 35) must equal v^2 / (2a)");
        Check(std::abs(DistanceMatching::ComputeStoppingDistance(6.0f, 35.0f) - (36.0f / 70.0f)) < 1e-5f,
              "ComputeStoppingDistance(6, 35) must equal v^2 / (2a)");
        Check(DistanceMatching::ComputeStoppingDistance(0.0f, 35.0f) == 0.0f,
              "ComputeStoppingDistance with zero speed must return 0");
        Check(DistanceMatching::ComputeStoppingDistance(3.0f, 0.0f) == 0.0f,
              "ComputeStoppingDistance with zero deceleration must return 0");

        // 2. Leading-edge plateau lookup on monotonic curves
        AnimationFloatCurve stopCurve;
        stopCurve.Id = "c-stop";
        stopCurve.Name = "Distance";
        stopCurve.Interpolation = AnimationInterpolation::Linear;
        stopCurve.Keys = {
            { 0.0f, -2.0f },
            { 0.5f, -1.0f },
            { 1.0f,  0.0f },
            { 1.5f,  0.0f },
            { 2.0f,  0.0f }
        };
        Check(std::abs(DistanceMatching::FindTimeForDistance(stopCurve, -2.5f) - 0.0f) < 1e-5f,
              "FindTimeForDistance below range clamps to first key timestamp");
        Check(std::abs(DistanceMatching::FindTimeForDistance(stopCurve, -0.5f) - 0.75f) < 1e-5f,
              "FindTimeForDistance linearly interpolates interior segment");
        Check(std::abs(DistanceMatching::FindZeroCrossingTime(stopCurve) - 1.0f) < 1e-5f,
              "FindZeroCrossingTime must return leading edge of terminal 0.0 plateau");

        // 3. BakeDistanceCurve with cm -> m -90 deg X parent transform (mirrors UE5 FBX_Node_0)
        Skeleton skel("UnitTestRig");
        Bone rootParent = MakeBone("FBX_Node_0", -1, glm::vec3(0.0f));
        rootParent.LocalTransform =
            glm::rotate(glm::mat4(1.0f), glm::radians(-90.0f), glm::vec3(1.0f, 0.0f, 0.0f)) *
            glm::scale(glm::mat4(1.0f), glm::vec3(0.01f));
        rootParent.InverseBindMatrix = glm::inverse(rootParent.LocalTransform);
        skel.AddBone(rootParent);
        skel.AddBone(MakeBone("root", 0, glm::vec3(0.0f)));

        AnimationClip bakeClip("Mock_Walk_Fwd_Stop", 2.0f, 30.0f);
        AnimationChannel rootCh;
        rootCh.BoneName = "root";
        rootCh.BoneIndex = 1;
        rootCh.Positions = {
            { 0.0f, glm::vec3(0.0f, 0.0f, 0.0f) },
            { 0.5f, glm::vec3(0.0f, 150.0f, 0.0f) },
            { 1.0f, glm::vec3(0.0f, 200.0f, 0.0f) },
            { 1.5f, glm::vec3(0.0f, 200.0f, 0.0f) },
            { 2.0f, glm::vec3(0.0f, 200.0f, 0.0f) }
        };
        bakeClip.AddChannel(rootCh);

        AnimationFloatCurve baked;
        std::string bakeDiag;
        Check(DistanceMatching::BakeDistanceCurve(bakeClip, &skel, DistanceCurveBakeOptions{}, baked, &bakeDiag),
              "BakeDistanceCurve should succeed on cm-scaled Z-up root bone");
        Check(baked.Keys.size() == 5u && std::abs(baked.Keys.front().Value - (-2.0f)) < 1e-4f,
              "Baked Stop curve must start at -2.0 m");
        Check(std::abs(DistanceMatching::FindZeroCrossingTime(baked) - 1.0f) < 1e-4f,
              "Baked Stop curve zero crossing must be at t=1.0s");

        // 4. Codec round-trip + semantic hash stability for DistanceMatchMode
        AnimatorControllerDefinition rtDef;
        rtDef.Id = "dm-test-ctrl";
        rtDef.Name = "DMTest";
        rtDef.SkeletonRef = "skel.kiteasset";
        rtDef.EntryStateId = "st-stop";
        ParameterDefinition distParam;
        distParam.Id = "p-stop-dist";
        distParam.Name = "StopDistance";
        distParam.Type = AnimatorParameterType::Float;
        distParam.Default = 0.0f;
        rtDef.Parameters.push_back(distParam);

        StateDefinition baseSt;
        baseSt.Id = "st-stop";
        baseSt.Name = "Stop";
        baseSt.NodeType = AnimationNodeType::Clip;
        baseSt.MotionAssetRef = "stop.kiteasset";
        baseSt.Loop = false;
        rtDef.States.push_back(baseSt);
        const uint64_t hashNone = rtDef.ComputeSemanticHash();

        rtDef.States[0].DistanceMatchingMode = DistanceMatchMode::ToTarget;
        rtDef.States[0].DistanceMatchParameter = "StopDistance";
        rtDef.States[0].DistanceMatchCurveName = "Distance";
        rtDef.States[0].DistanceMatchMinPlayRate = 0.4f;
        rtDef.States[0].DistanceMatchMaxPlayRate = 2.5f;
        const uint64_t hashDM = rtDef.ComputeSemanticHash();
        Check(hashDM != hashNone, "Enabling DistanceMatchingMode must change controller semantic hash");

        AssetDocument encodedDoc;
        Check(AnimationAssetCodec::EncodeAnimatorController(rtDef, encodedDoc),
              "EncodeAnimatorController with DistanceMatchingMode failed");
        AnimatorControllerDefinition decodedDef;
        std::string decErr;
        Check(AnimationAssetCodec::DecodeAnimatorController(encodedDoc, decodedDef, &decErr),
              "DecodeAnimatorController with DistanceMatchingMode failed");
        Check(decodedDef.States.size() == 1u &&
              decodedDef.States[0].DistanceMatchingMode == DistanceMatchMode::ToTarget &&
              decodedDef.States[0].DistanceMatchParameter == "StopDistance" &&
              decodedDef.States[0].DistanceMatchCurveName == "Distance" &&
              std::abs(decodedDef.States[0].DistanceMatchMinPlayRate - 0.4f) < 1e-5f &&
              std::abs(decodedDef.States[0].DistanceMatchMaxPlayRate - 2.5f) < 1e-5f,
              "DistanceMatchingMode fields must round-trip cleanly through codec");

        // 5. Real Lyra_Manny_Controller runtime Distance Matching verification
        const std::filesystem::path contentDir = std::filesystem::current_path() / "Samples/LyraAniGym/Content";
        const std::filesystem::path prevAssetDir = FileSystem::GetAssetDirectory();
        FileSystem::SetAssetDirectory(contentDir);
        auto prog = precompiledLyraProg;
        if (!prog) {
            const std::filesystem::path skelPath = contentDir / "characters/Lyra_Manny/Lyra_Manny_Skeleton.kiteasset";
            const std::filesystem::path ctrlPath = contentDir / "characters/Lyra_Manny/Lyra_Manny_Controller.kiteasset";
            if (!std::filesystem::exists(ctrlPath) || !std::filesystem::exists(skelPath)) {
                std::cout << "  [SKIP] Lyra assets missing\n";
                FileSystem::SetAssetDirectory(prevAssetDir);
                return;
            }
            SkeletonDefinition skelDef;
            std::string err;
            Check(AnimationAssetCodec::LoadSkeleton(skelPath.string(), skelDef, &err), "Load Lyra skeleton failed");
            auto lyraSkel = BuildAnimationSkeleton(skelDef, &err);
            AnimatorControllerDefinition lyraCtrl;
            Check(AnimationAssetCodec::LoadAnimatorController(ctrlPath.string(), lyraCtrl, &err), "Load Lyra controller failed");
            auto sm = AnimationAssetCodec::CompileStateMachineFromDefinition(lyraCtrl, lyraSkel, ctrlPath.string(), &err);
            Check(sm != nullptr && sm->GetCompiledProgram() != nullptr, "Compile Lyra controller failed");
            if (!sm || !sm->GetCompiledProgram()) {
                FileSystem::SetAssetDirectory(prevAssetDir);
                return;
            }
            prog = sm->GetCompiledProgram();
        }

        // 5a. Walk stop: skips walk lead-in and lands >= 0.85s immediately
        {
            AnimatorInstanceState inst;
            inst.Initialize(prog);
            inst.SetBool("IsMoving", true);
            inst.SetFloat("ForwardSpeed", 3.0f);
            inst.SetFloat("StrafeSpeed", 0.0f);
            inst.SetFloat("StopForwardSpeed", 3.0f);
            inst.SetFloat("StopStrafeSpeed", 0.0f);
            Check(inst.SetCurrentState("Cycle", 0.0f), "Jump to Cycle failed");

            inst.SetFloat("StopDistance", 0.13f);
            inst.SetBool("IsMoving", false);
            inst.StepFixed(1.0f / 60.0f);
            Check(inst.GetCurrentStateName() == "Stop" && inst.IsInertializing(),
                  "Cycle -> Stop must initiate inertialized transition immediately into Stop");
            const float walkTransT = inst.GetCurrentStateTime();
            std::cout << "  [DM] Walk Stop transition time at 0.13m = " << walkTransT << "s\n";
            Check(walkTransT >= 0.85f && walkTransT <= 1.15f,
                  "Walk Stop via transition at 0.13m must skip ~0.85s lead-in");

            // Also verify instant manual entry lands right inside [0.85, 1.10]
            Check(inst.SetCurrentState("Stop", 0.0f), "Manual entry to Stop failed");
            const float walkEntryT = inst.GetCurrentStateTime();
            std::cout << "  [DM] Walk Stop entry time at 0.13m = " << walkEntryT << "s\n";
            Check(walkEntryT >= 0.85f && walkEntryT <= 1.10f,
                  "Walk Stop at 0.13m must skip ~0.85s lead-in");

            float prevT = walkEntryT;
            for (float d : { 0.08f, 0.03f, 0.0f }) {
                inst.SetFloat("StopDistance", d);
                inst.StepFixed(1.0f / 60.0f);
                const float curT = inst.GetCurrentStateTime();
                Check(curT + 1e-5f >= prevT, "Walk Stop time must advance monotonically");
                prevT = curT;
            }
            for (int i = 0; i < 60 && inst.GetCurrentStateName() != "Idle"; ++i) {
                inst.StepFixed(0.05f);
            }
            Check(inst.GetCurrentStateName() == "Idle", "Walk Stop must settle cleanly into Idle");
        }

        // 5b. Jog stop: enters inside braking window (~0.25..0.55s) and reaches ~0.70s
        {
            AnimatorInstanceState inst;
            inst.Initialize(prog);
            inst.SetFloat("StopForwardSpeed", 6.0f);
            inst.SetFloat("StopStrafeSpeed", 0.0f);
            inst.SetFloat("StopDistance", 0.51f);
            Check(inst.SetCurrentState("Stop", 0.0f), "Manual entry to Jog Stop failed");
            const float jogEntryT = inst.GetCurrentStateTime();
            std::cout << "  [DM] Jog Stop entry time at 0.51m = " << jogEntryT << "s\n";
            Check(jogEntryT >= 0.25f && jogEntryT <= 0.55f,
                  "Jog Stop at 0.51m must enter inside braking window");
            inst.SetFloat("StopDistance", 0.02f);
            inst.StepFixed(1.0f / 60.0f);
            Check(inst.GetCurrentStateTime() >= 0.62f,
                  "Jog Stop at 0.02m must advance near plant time (~0.70s)");
        }

        // 5b2. Crouch stop Distance Matching: skips lead-in when StopDistance=0.13m and settles cleanly into CrouchIdle
        {
            AnimatorInstanceState inst;
            inst.Initialize(prog);
            inst.SetBool("IsCrouching", true);
            inst.SetFloat("StopForwardSpeed", 3.0f);
            inst.SetFloat("StopStrafeSpeed", 0.0f);
            inst.SetFloat("StopDistance", 0.13f);
            Check(inst.SetCurrentState("CrouchStop", 0.0f), "Manual entry to CrouchStop failed");
            const float cStopT = inst.GetCurrentStateTime();
            std::cout << "  [DM] Crouch Stop entry time at 0.13m = " << cStopT << "s\n";
            Check(cStopT >= 0.28f && cStopT <= 0.42f,
                  "CrouchStop at 0.13m must distance-match to ~0.333s braking time");
            inst.SetFloat("StopDistance", 0.0f);
            inst.SetBool("IsMoving", false);
            for (int i = 0; i < 80 && inst.GetCurrentStateName() != "CrouchIdle"; ++i) {
                inst.StepFixed(0.05f);
            }
            Check(inst.GetCurrentStateName() == "CrouchIdle", "CrouchStop must settle cleanly into CrouchIdle");
        }

        // 5c. Diagonal stop: evaluates cleanly with zero NaN matrices and exits to Idle
        {
            AnimatorInstanceState inst;
            inst.Initialize(prog);
            inst.SetFloat("StopForwardSpeed", 2.12f);
            inst.SetFloat("StopStrafeSpeed", 2.12f);
            inst.SetFloat("StopDistance", 0.13f);
            Check(inst.SetCurrentState("Stop", 0.0f), "Manual entry to Diagonal Stop failed");
            inst.StepFixed(1.0f / 60.0f);
            bool allFinite = true;
            for (const auto& m : inst.GetSkinningMatrices()) {
                for (int c = 0; c < 4; ++c) {
                    for (int r = 0; r < 4; ++r) {
                        if (!std::isfinite(m[c][r])) allFinite = false;
                    }
                }
            }
            Check(allFinite, "Diagonal Stop skinning matrices must all be finite");
            inst.SetFloat("StopDistance", 0.0f);
            for (int i = 0; i < 60 && inst.GetCurrentStateName() != "Idle"; ++i) {
                inst.StepFixed(0.05f);
            }
            Check(inst.GetCurrentStateName() == "Idle", "Diagonal Stop must exit cleanly to Idle");
        }

        // 5d. AdvanceByDistance on Start state (entry seek + play-rate matching + fallback)
        {
            AnimatorInstanceState instSlow;
            instSlow.Initialize(prog);
            instSlow.SetBool("IsMoving", true);
            instSlow.SetFloat("ForwardSpeed", 3.0f);
            instSlow.SetFloat("StrafeSpeed", 0.0f);
            instSlow.SetFloat("MoveDistanceDelta", 0.002f);
            Check(instSlow.SetCurrentState("Start", 0.0f), "Start (slow) entry failed");
            instSlow.StepFixed(1.0f / 30.0f);

            AnimatorInstanceState instFast;
            instFast.Initialize(prog);
            instFast.SetBool("IsMoving", true);
            instFast.SetFloat("ForwardSpeed", 3.0f);
            instFast.SetFloat("StrafeSpeed", 0.0f);
            instFast.SetFloat("MoveDistanceDelta", 0.05f);
            Check(instFast.SetCurrentState("Start", 0.0f), "Start (fast) entry failed");
            instFast.StepFixed(1.0f / 30.0f);

            std::cout << "  [DM] Start Fwd advance: slow=" << instSlow.GetCurrentStateTime()
                      << "s fast=" << instFast.GetCurrentStateTime() << "s\n";
            Check(instFast.GetCurrentStateTime() > instSlow.GetCurrentStateTime() + 1e-4f,
                  "Larger MoveDistanceDelta must advance Start further than smaller delta");
            Check(instFast.GetCurrentStateTime() >= 0.15f,
                  "Walk_Fwd_Start at 0.05m must skip standing lead-in immediately");

            // Walk_Bwd_Start has a ~0.44s dead standing lead-in before reaching 0.05m
            AnimatorInstanceState instBwd;
            instBwd.Initialize(prog);
            instBwd.SetBool("IsMoving", true);
            instBwd.SetFloat("ForwardSpeed", -3.0f);
            instBwd.SetFloat("StrafeSpeed", 0.0f);
            instBwd.SetFloat("MoveDistanceDelta", 0.05f);
            Check(instBwd.SetCurrentState("Start", 0.0f), "Start (bwd) entry failed");
            instBwd.StepFixed(1.0f / 30.0f);
            std::cout << "  [DM] Start Bwd entry+1tick at 0.05m = " << instBwd.GetCurrentStateTime() << "s\n";
            Check(instBwd.GetCurrentStateTime() >= 0.40f,
                  "Walk_Bwd_Start at 0.05m must skip dead standing lead-in immediately");

            // Fallback when MoveDistanceDelta == 0.0 exits cleanly to Cycle
            AnimatorInstanceState instZero;
            instZero.Initialize(prog);
            instZero.SetBool("IsMoving", true);
            instZero.SetFloat("ForwardSpeed", 3.0f);
            instZero.SetFloat("StrafeSpeed", 0.0f);
            instZero.SetFloat("MoveDistanceDelta", 0.0f);
            Check(instZero.SetCurrentState("Start", 0.0f), "Start (zero) entry failed");
            for (int i = 0; i < 40 && instZero.GetCurrentStateName() != "Cycle"; ++i) {
                instZero.StepFixed(0.05f);
            }
            Check(instZero.GetCurrentStateName() == "Cycle",
                  "Start with MoveDistanceDelta=0 must fall back to normal time and reach Cycle");
        }

        // 5e. Start -> Stop inertialized transition continuity when releasing W (ForwardSpeed/StrafeSpeed -> 0)
        {
            AnimatorInstanceState inst;
            inst.Initialize(prog);
            inst.SetBool("IsMoving", true);
            inst.SetFloat("ForwardSpeed", 3.0f);
            inst.SetFloat("StrafeSpeed", 0.0f);
            inst.SetFloat("MoveDistanceDelta", 0.05f);
            Check(inst.SetCurrentState("Start", 0.0f), "Start continuity entry failed");
            for (int i = 0; i < 6; ++i) {
                inst.StepFixed(1.0f / 60.0f);
            }
            const int pelvisIdx = prog->Rig->FindBoneIndex("pelvis");
            Check(pelvisIdx >= 0, "Lyra skeleton must contain pelvis bone");
            if (pelvisIdx >= 0) {
                const glm::quat qBefore = glm::normalize(inst.GetCurrentPose().Transforms[static_cast<size_t>(pelvisIdx)].Rotation);
                inst.SetBool("IsMoving", false);
                inst.SetFloat("ForwardSpeed", 0.0f);
                inst.SetFloat("StrafeSpeed", 0.0f);
                inst.SetFloat("StopForwardSpeed", 3.0f);
                inst.SetFloat("StopStrafeSpeed", 0.0f);
                inst.SetFloat("StopDistance", 0.08f);
                inst.StepFixed(1.0f / 60.0f);
                Check(inst.GetCurrentStateName() == "Stop" && inst.IsInertializing(),
                      "Releasing W in Start must inertialize into Stop");
                const glm::quat qAfter = glm::normalize(inst.GetCurrentPose().Transforms[static_cast<size_t>(pelvisIdx)].Rotation);
                const float d = std::min(1.0f, std::abs(glm::dot(qBefore, qAfter)));
                const float angleDeg = glm::degrees(2.0f * std::acos(d));
                std::cout << "  [DM] Start->Stop pelvis continuity delta = " << angleDeg << " deg\n";
                Check(angleDeg < 25.0f,
                      "Start->Stop inertialized transition must not snap pelvis sideways/crouch");
            }
        }

        // 5f. Mid-state dominant clip switch inside Start must inertialize automatically
        {
            AnimatorInstanceState inst;
            inst.Initialize(prog);
            inst.SetBool("IsMoving", true);
            inst.SetFloat("ForwardSpeed", 3.0f);
            inst.SetFloat("StrafeSpeed", 0.0f);
            inst.SetFloat("MoveDistanceDelta", 0.05f);
            Check(inst.SetCurrentState("Start", 0.0f), "Start direction-switch entry failed");
            for (int i = 0; i < 6; ++i) {
                inst.StepFixed(1.0f / 60.0f);
            }
            const int pelvisIdx = prog->Rig->FindBoneIndex("pelvis");
            Check(pelvisIdx >= 0, "Lyra skeleton must contain pelvis bone");
            if (pelvisIdx >= 0) {
                const glm::quat qBefore = glm::normalize(inst.GetCurrentPose().Transforms[static_cast<size_t>(pelvisIdx)].Rotation);
                inst.SetFloat("ForwardSpeed", 0.0f);
                inst.SetFloat("StrafeSpeed", 3.0f);
                inst.StepFixed(1.0f / 60.0f);
                Check(inst.GetCurrentStateName() == "Start",
                      "1-frame direction switch inside Start must remain in Start");
                Check(inst.IsInertializing(),
                      "1-frame dominant clip switch inside Start must trigger inertialization");
                const glm::quat qAfter = glm::normalize(inst.GetCurrentPose().Transforms[static_cast<size_t>(pelvisIdx)].Rotation);
                const float d = std::min(1.0f, std::abs(glm::dot(qBefore, qAfter)));
                const float angleDeg = glm::degrees(2.0f * std::acos(d));
                std::cout << "  [DM] Start Fwd->Right pelvis continuity delta = " << angleDeg << " deg\n";
                Check(angleDeg < 20.0f,
                      "1-frame dominant clip switch inside Start must not hard-cut pelvis orientation");
                for (int i = 0; i < 12; ++i) {
                    inst.StepFixed(1.0f / 60.0f);
                }
                bool allFinite = true;
                for (const auto& m : inst.GetSkinningMatrices()) {
                    for (int c = 0; c < 4; ++c) {
                        for (int r = 0; r < 4; ++r) {
                            if (!std::isfinite(m[c][r])) allFinite = false;
                        }
                    }
                }
                Check(allFinite, "Start direction-switch skinning matrices must remain finite");
            }
        }

        FileSystem::SetAssetDirectory(prevAssetDir);
    }

    void TestLyraPistolLinkedTurnStateTracking(const std::shared_ptr<const CompiledControllerProgram>& hostProg) {
        std::cout << "[Test] TestLyraPistolLinkedTurnStateTracking\n";
        Check(hostProg != nullptr && hostProg->Rig != nullptr, "Host Lyra program must be available");
        if (!hostProg || !hostProg->Rig) return;

        const std::filesystem::path contentDir = std::filesystem::current_path() / "Samples/LyraAniGym/Content";
        const std::filesystem::path pistolPath = contentDir / "characters/Lyra_Manny/Lyra_Manny_Pistol_Layer.kiteasset";
        if (!std::filesystem::exists(pistolPath)) {
            std::cerr << "[FAIL] Pistol layer missing at " << pistolPath << "\n";
            ++g_Failures;
            return;
        }

        const std::filesystem::path prevAssetDir = FileSystem::GetAssetDirectory();
        FileSystem::SetAssetDirectory(contentDir);

        AnimatorControllerDefinition pistolDef;
        std::string err;
        Check(AnimationAssetCodec::LoadAnimatorController(pistolPath.string(), pistolDef, &err),
              "Load Lyra_Manny_Pistol_Layer failed");
        if (!err.empty()) std::cerr << "  load err: " << err << "\n";

        std::string compileDiag;
        auto pistolSm = AnimationAssetCodec::CompileStateMachineFromDefinition(
            pistolDef, hostProg->Rig, pistolPath.string(), &compileDiag);
        Check(pistolSm != nullptr && pistolSm->GetCompiledProgram() != nullptr,
              "Compile Lyra_Manny_Pistol_Layer failed");
        if (!pistolSm && !compileDiag.empty()) std::cerr << "  compile diag: " << compileDiag << "\n";

        if (pistolSm && pistolSm->GetCompiledProgram()) {
            const auto pistolProg = pistolSm->GetCompiledProgram();

            // Verify Pistol Cycle and CrouchCycle locomotion clips carry both LeftFootDown and RightFootDown SyncMarkers
            for (const char* stateName : { "Cycle", "CrouchCycle" }) {
                const auto it = pistolProg->StateLookup.find(stateName);
                Check(it != pistolProg->StateLookup.end(), (std::string("Pistol missing state ") + stateName).c_str());
                if (it != pistolProg->StateLookup.end()) {
                    const auto& st = pistolProg->States[static_cast<size_t>(it->second)];
                    Check(st.Blend2D != nullptr, (std::string("Pistol ") + stateName + " must have Blend2D").c_str());
                    if (st.Blend2D) {
                        for (const auto& pt : st.Blend2D->GetPoints()) {
                            if (!pt.Clip || glm::length(pt.Position) < 0.1f) continue;
                            bool hasL = false, hasR = false;
                            for (const auto& m : pt.Clip->GetSyncMarkers()) {
                                if (m.Name == "LeftFootDown") hasL = true;
                                if (m.Name == "RightFootDown") hasR = true;
                            }
                            Check(hasL && hasR, (std::string("Pistol ") + stateName + " clip must have LeftFootDown and RightFootDown SyncMarkers").c_str());
                        }
                    }
                }
            }

            AnimatorInstanceState inst;
            inst.Initialize(hostProg);

            std::string linkDiag;
            Check(inst.LinkLayerProgram("WeaponLocomotion", pistolProg, 0.0f, &linkDiag),
                  "LinkLayerProgram(WeaponLocomotion) failed");
            if (!linkDiag.empty()) std::cerr << "  link diag: " << linkDiag << "\n";
            Check(inst.IsLayerLinked("WeaponLocomotion"), "WeaponLocomotion must be linked");

            constexpr float dt = 1.0f / 60.0f;
            inst.StepFixed(dt);
            Check(inst.GetLinkedLayerCurrentStateName("WeaponLocomotion") == "Idle",
                  "Initial linked Pistol layer state must be Idle");

            // Trigger TurnLeft90 on both Host (Unarmed 1.833s) and Linked (Pistol 1.700s).
            inst.SetInt("TurnInPlaceDir", -1);
            bool enteredBoth = false;
            for (int i = 0; i < 30; ++i) {
                inst.StepFixed(dt);
                if (inst.GetLinkedLayerCurrentStateName("WeaponLocomotion") == "TurnLeft90" &&
                    inst.GetCurrentStateName() == "TurnLeft90") {
                    enteredBoth = true;
                    break;
                }
            }
            Check(enteredBoth, "Both Host and linked Pistol layer must enter TurnLeft90");
            inst.SetInt("TurnInPlaceDir", 0);

            float pistolExitTime = -1.0f;
            float hostExitTime = -1.0f;
            for (int i = 1; i <= 180; ++i) {
                inst.StepFixed(dt);
                const float t = static_cast<float>(i) * dt;
                if (pistolExitTime < 0.0f &&
                    inst.GetLinkedLayerCurrentStateName("WeaponLocomotion") == "Idle") {
                    pistolExitTime = t;
                }
                if (hostExitTime < 0.0f && inst.GetCurrentStateName() == "Idle") {
                    hostExitTime = t;
                }
                if (pistolExitTime >= 0.0f && hostExitTime >= 0.0f) {
                    break;
                }
            }
            std::cout << "  [TurnSync] TurnLeft90 exit: pistol=" << pistolExitTime
                      << "s host=" << hostExitTime << "s\n";
            Check(pistolExitTime >= 0.0f && hostExitTime >= 0.0f,
                  "Both Pistol and Host must exit TurnLeft90 back to Idle");
            Check(pistolExitTime + 0.05f < hostExitTime,
                  "GetLinkedLayerCurrentStateName must observe Pistol TurnLeft90 exiting before Unarmed");

            // Verify IdleADS -> TurnRight90 -> Idle when IsADS clears on turn start.
            inst.SetBool("IsADS", true);
            bool enteredADS = false;
            for (int i = 0; i < 30; ++i) {
                inst.StepFixed(dt);
                if (inst.GetLinkedLayerCurrentStateName("WeaponLocomotion") == "IdleADS") {
                    enteredADS = true;
                    break;
                }
            }
            Check(enteredADS, "Linked Pistol layer must enter IdleADS when IsADS=true");

            inst.SetInt("TurnInPlaceDir", 1);
            inst.SetBool("IsADS", false);
            bool enteredADSTurn = false;
            for (int i = 0; i < 30; ++i) {
                inst.StepFixed(dt);
                if (inst.GetLinkedLayerCurrentStateName("WeaponLocomotion") == "TurnRight90") {
                    enteredADSTurn = true;
                    break;
                }
            }
            Check(enteredADSTurn, "IdleADS must transition directly to TurnRight90 when TurnInPlaceDir=1");
            inst.SetInt("TurnInPlaceDir", 0);

            bool exitedADSTurn = false;
            for (int i = 0; i < 180; ++i) {
                inst.StepFixed(dt);
                if (inst.GetLinkedLayerCurrentStateName("WeaponLocomotion") == "Idle") {
                    exitedADSTurn = true;
                    break;
                }
            }
            Check(exitedADSTurn, "TurnRight90 started from IdleADS must exit cleanly back to Idle");

            // Verify Pistol Cycle (Jog Fwd/Left) and InAir (JumpApex/FallLoop/Land) keep root translation zeroed.
            const int rootIdx = hostProg->Rig->FindBoneIndex("root");
            Check(rootIdx >= 0, "Lyra skeleton must contain root bone");
            if (rootIdx >= 0) {
                float maxRootLen = 0.0f;
                inst.SetBool("IsGrounded", true);
                inst.SetBool("IsMoving", true);
                inst.SetFloat("ForwardSpeed", 6.0f);
                inst.SetFloat("StrafeSpeed", 0.0f);
                for (int i = 0; i < 30; ++i) {
                    inst.StepFixed(dt);
                    maxRootLen = std::max(maxRootLen,
                        glm::length(inst.GetCurrentPose().Transforms[static_cast<size_t>(rootIdx)].Translation));
                }
                inst.SetFloat("ForwardSpeed", 0.0f);
                inst.SetFloat("StrafeSpeed", -6.0f);
                for (int i = 0; i < 30; ++i) {
                    inst.StepFixed(dt);
                    maxRootLen = std::max(maxRootLen,
                        glm::length(inst.GetCurrentPose().Transforms[static_cast<size_t>(rootIdx)].Translation));
                }
                inst.SetBool("IsGrounded", false);
                inst.SetFloat("VerticalVelocity", -2.0f);
                for (int i = 0; i < 20; ++i) {
                    inst.StepFixed(dt);
                    maxRootLen = std::max(maxRootLen,
                        glm::length(inst.GetCurrentPose().Transforms[static_cast<size_t>(rootIdx)].Translation));
                }
                std::cout << "  [PistolRoot] max root translation = " << maxRootLen << " m\n";
                Check(maxRootLen < 0.05f,
                      "Linked Pistol locomotion and InAir clips must not carry baked root translation");
                inst.SetBool("IsGrounded", true);
                inst.SetBool("IsMoving", false);
                inst.SetFloat("ForwardSpeed", 0.0f);
                inst.SetFloat("StrafeSpeed", 0.0f);
            }

            Check(inst.UnlinkLayerProgram("WeaponLocomotion", 0.0f), "UnlinkLayerProgram(WeaponLocomotion) failed");
            Check(inst.GetLinkedLayerCurrentStateName("WeaponLocomotion").empty(),
                  "Unlinked WeaponLocomotion slot must return empty state name");
        }

        // Verify Pistol -> Rifle hot-swap, IdleADS -> TurnRight90 -> Idle, and zero root translation
        const std::filesystem::path riflePath = contentDir / "characters/Lyra_Manny/Lyra_Manny_Rifle_Layer.kiteasset";
        Check(std::filesystem::exists(riflePath), "Lyra_Manny_Rifle_Layer must exist");
        if (std::filesystem::exists(riflePath)) {
            AnimatorControllerDefinition rifleDef;
            std::string rErr;
            Check(AnimationAssetCodec::LoadAnimatorController(riflePath.string(), rifleDef, &rErr),
                  "Load Lyra_Manny_Rifle_Layer failed");
            std::string rCompileDiag;
            auto rifleSm = AnimationAssetCodec::CompileStateMachineFromDefinition(
                rifleDef, hostProg->Rig, riflePath.string(), &rCompileDiag);
            Check(rifleSm != nullptr && rifleSm->GetCompiledProgram() != nullptr,
                  "Compile Lyra_Manny_Rifle_Layer failed");
            if (!rifleSm && !rCompileDiag.empty()) std::cerr << "  rifle compile diag: " << rCompileDiag << "\n";

            if (rifleSm && rifleSm->GetCompiledProgram()) {
                const auto rifleProg = rifleSm->GetCompiledProgram();

                // Verify Rifle Start/Stop/Pivot/Crouch* states all loaded Distance curves (FloatCurve vs Curve regression guard)
                for (const char* stateName : { "Start", "Stop", "Pivot", "CrouchStart", "CrouchStop", "CrouchPivot" }) {
                    const auto it = rifleProg->StateLookup.find(stateName);
                    Check(it != rifleProg->StateLookup.end(), (std::string("Rifle missing state ") + stateName).c_str());
                    if (it != rifleProg->StateLookup.end()) {
                        const auto& st = rifleProg->States[static_cast<size_t>(it->second)];
                        Check(st.Blend2D != nullptr, (std::string("Rifle ") + stateName + " must have Blend2D").c_str());
                        if (st.Blend2D) {
                            const size_t ptCount = st.Blend2D->GetPointCount();
                            Check(!st.PointDistanceCurves.empty() && st.PointDistanceCurves.size() == ptCount,
                                  (std::string("Rifle ") + stateName + " must populate PointDistanceCurves for all BlendPoints").c_str());
                            for (size_t pi = 0; pi < st.PointDistanceCurves.size(); ++pi) {
                                Check(st.PointDistanceCurves[pi] != nullptr && !st.PointDistanceCurves[pi]->Keys.empty(),
                                      (std::string("Rifle ") + stateName + " BlendPoint[" + std::to_string(pi) + "] missing Distance FloatCurve").c_str());
                            }
                        }
                    }
                }

                // Verify Rifle Cycle and CrouchCycle locomotion clips carry both LeftFootDown and RightFootDown SyncMarkers
                for (const char* stateName : { "Cycle", "CrouchCycle" }) {
                    const auto it = rifleProg->StateLookup.find(stateName);
                    Check(it != rifleProg->StateLookup.end(), (std::string("Rifle missing state ") + stateName).c_str());
                    if (it != rifleProg->StateLookup.end()) {
                        const auto& st = rifleProg->States[static_cast<size_t>(it->second)];
                        Check(st.Blend2D != nullptr, (std::string("Rifle ") + stateName + " must have Blend2D").c_str());
                        if (st.Blend2D) {
                            for (const auto& pt : st.Blend2D->GetPoints()) {
                                if (!pt.Clip || glm::length(pt.Position) < 0.1f) continue;
                                bool hasL = false, hasR = false;
                                for (const auto& m : pt.Clip->GetSyncMarkers()) {
                                    if (m.Name == "LeftFootDown") hasL = true;
                                    if (m.Name == "RightFootDown") hasR = true;
                                }
                                Check(hasL && hasR, (std::string("Rifle ") + stateName + " clip must have LeftFootDown and RightFootDown SyncMarkers").c_str());
                            }
                        }
                    }
                }

                // Verify Rifle Pivot Distance Matching at A->D reversal (StrafeSpeed=+6.0, PivotDistance=0.6m)
                {
                    AnimatorInstanceState pivotInst;
                    pivotInst.Initialize(hostProg);
                    std::string pDiag;
                    Check(pivotInst.LinkLayerProgram("WeaponLocomotion", rifleProg, 0.0f, &pDiag),
                          "LinkLayerProgram(WeaponLocomotion, Rifle) for Pivot test failed");
                    constexpr float pdt = 1.0f / 60.0f;
                    pivotInst.SetBool("IsGrounded", true);
                    pivotInst.SetBool("IsMoving", true);
                    pivotInst.SetFloat("ForwardSpeed", 0.0f);
                    pivotInst.SetFloat("StrafeSpeed", -6.0f);
                    pivotInst.SetFloat("Speed", 6.0f);
                    pivotInst.StepFixed(pdt);
                    pivotInst.SetFloat("StrafeSpeed", 6.0f);
                    pivotInst.SetFloat("PivotDistance", 0.6f);
                    pivotInst.SetBool("IsPivoting", true);
                    bool enteredPivot = false;
                    for (int i = 0; i < 15; ++i) {
                        pivotInst.StepFixed(pdt);
                        if (pivotInst.GetLinkedLayerCurrentStateName("WeaponLocomotion") == "Pivot") {
                            enteredPivot = true;
                            break;
                        }
                    }
                    Check(enteredPivot, "Rifle must enter Pivot on A->D reversal");
                    const auto pit = rifleProg->StateLookup.find("Pivot");
                    if (pit != rifleProg->StateLookup.end()) {
                        const auto& pst = rifleProg->States[static_cast<size_t>(pit->second)];
                        if (pst.Blend2D) {
                            const auto& pts = pst.Blend2D->GetPoints();
                            for (size_t pi = 0; pi < pts.size() && pi < pst.PointDistanceCurves.size(); ++pi) {
                                if (pts[pi].Position.x > 5.0f && pst.PointDistanceCurves[pi]) {
                                    const float matchedT = DistanceMatching::FindTimeForDistance(*pst.PointDistanceCurves[pi], -0.6f);
                                    std::cout << "  [RiflePivotDM] StrafeSpeed=+6 PivotDist=0.6m -> matchedT=" << matchedT << "s\n";
                                    Check(matchedT > 0.15f, "Rifle Pivot DistanceMatching at PivotDistance=0.6m must advance past t=0.15s");
                                }
                            }
                        }
                    }
                }

                AnimatorInstanceState inst;
                inst.Initialize(hostProg);
                std::string linkDiag;
                Check(inst.LinkLayerProgram("WeaponLocomotion", rifleProg, 0.0f, &linkDiag),
                      "LinkLayerProgram(WeaponLocomotion, Rifle) failed");
                constexpr float dt = 1.0f / 60.0f;
                inst.StepFixed(dt);
                Check(inst.GetLinkedLayerCurrentStateName("WeaponLocomotion") == "Idle",
                      "Initial linked Rifle layer state must be Idle");

                // Verify IdleADS -> TurnRight90 -> Idle on Rifle
                inst.SetBool("IsADS", true);
                bool enteredADS = false;
                for (int i = 0; i < 30; ++i) {
                    inst.StepFixed(dt);
                    if (inst.GetLinkedLayerCurrentStateName("WeaponLocomotion") == "IdleADS") {
                        enteredADS = true;
                        break;
                    }
                }
                Check(enteredADS, "Linked Rifle layer must enter IdleADS when IsADS=true");
                inst.SetInt("TurnInPlaceDir", 1);
                inst.SetBool("IsADS", false);
                bool enteredTurn = false;
                for (int i = 0; i < 30; ++i) {
                    inst.StepFixed(dt);
                    if (inst.GetLinkedLayerCurrentStateName("WeaponLocomotion") == "TurnRight90") {
                        enteredTurn = true;
                        break;
                    }
                }
                Check(enteredTurn, "Rifle IdleADS must transition directly to TurnRight90");
                inst.SetInt("TurnInPlaceDir", 0);
                bool exitedTurn = false;
                for (int i = 0; i < 180; ++i) {
                    inst.StepFixed(dt);
                    if (inst.GetLinkedLayerCurrentStateName("WeaponLocomotion") == "Idle") {
                        exitedTurn = true;
                        break;
                    }
                }
                Check(exitedTurn, "Rifle TurnRight90 must exit cleanly back to Idle");

                // Verify Rifle Cycle (Jog Fwd/Left) and InAir keep root translation zeroed
                const int rootIdx = hostProg->Rig->FindBoneIndex("root");
                if (rootIdx >= 0) {
                    float maxRootLen = 0.0f;
                    inst.SetBool("IsGrounded", true);
                    inst.SetBool("IsMoving", true);
                    inst.SetFloat("ForwardSpeed", 6.0f);
                    inst.SetFloat("StrafeSpeed", 0.0f);
                    for (int i = 0; i < 30; ++i) {
                        inst.StepFixed(dt);
                        maxRootLen = std::max(maxRootLen,
                            glm::length(inst.GetCurrentPose().Transforms[static_cast<size_t>(rootIdx)].Translation));
                    }
                    inst.SetFloat("ForwardSpeed", 0.0f);
                    inst.SetFloat("StrafeSpeed", -6.0f);
                    for (int i = 0; i < 30; ++i) {
                        inst.StepFixed(dt);
                        maxRootLen = std::max(maxRootLen,
                            glm::length(inst.GetCurrentPose().Transforms[static_cast<size_t>(rootIdx)].Translation));
                    }
                    inst.SetBool("IsGrounded", false);
                    inst.SetFloat("VerticalVelocity", -2.0f);
                    for (int i = 0; i < 20; ++i) {
                        inst.StepFixed(dt);
                        maxRootLen = std::max(maxRootLen,
                            glm::length(inst.GetCurrentPose().Transforms[static_cast<size_t>(rootIdx)].Translation));
                    }
                    std::cout << "  [RifleRoot] max root translation = " << maxRootLen << " m\n";
                    Check(maxRootLen < 0.05f,
                          "Linked Rifle locomotion and InAir clips must not carry baked root translation");
                }
            }
        }

        // Verify AnimationStudioPanel live preview Linked Layer switcher API (Pistol -> Rifle -> Clear)
        {
            const std::filesystem::path hostPath = contentDir / "characters/Lyra_Manny/Lyra_Manny_Controller.kiteasset";
            AnimationStudioPanel panel;
            std::string openErr;
            Check(panel.OpenAsset(hostPath, &openErr), "AnimationStudioPanel failed to open Lyra host controller");
            std::string linkErr;
            Check(panel.SetPreviewLinkedLayer("WeaponLocomotion", pistolPath, 0.0f, &linkErr),
                  "AnimationStudioPanel::SetPreviewLinkedLayer(Pistol) failed");
            if (!linkErr.empty()) std::cerr << "  panel link err: " << linkErr << "\n";
            Check(panel.GetPreviewControllerAnimator() != nullptr &&
                      panel.GetPreviewControllerAnimator()->IsLayerLinked("WeaponLocomotion"),
                  "Preview animator must report WeaponLocomotion linked");
            Check(panel.GetPreviewLinkedLayerPath("WeaponLocomotion") == pistolPath,
                  "Preview linked layer path must match Pistol layer asset");
            if (std::filesystem::exists(riflePath)) {
                Check(panel.SetPreviewLinkedLayer("WeaponLocomotion", riflePath, 0.0f, &linkErr),
                      "AnimationStudioPanel::SetPreviewLinkedLayer(Rifle) hot-swap failed");
                Check(panel.GetPreviewLinkedLayerPath("WeaponLocomotion") == riflePath,
                      "Preview linked layer path must match Rifle layer asset after hot-swap");
            }
            Check(panel.ClearPreviewLinkedLayer("WeaponLocomotion", 0.0f),
                  "AnimationStudioPanel::ClearPreviewLinkedLayer failed");
            Check(!panel.GetPreviewControllerAnimator()->IsLayerLinked("WeaponLocomotion") &&
                      panel.GetPreviewLinkedLayerPath("WeaponLocomotion").empty(),
                  "Cleared preview linked layer must unlink cleanly");
        }

        FileSystem::SetAssetDirectory(prevAssetDir);
    }

    void TestAnimationResourceCacheControllersAndMontages() {
        std::cout << "[M59] AnimationResourceCache: controller & montage path normalization + caching\n";
        const std::filesystem::path contentDir = "Samples/LyraAniGym/Content";
        const std::filesystem::path ctrlPath = contentDir / "characters/SK_Pistol/SK_Pistol_Controller.kiteasset";
        const std::filesystem::path mtgPath = contentDir / "characters/Lyra_Manny/montages/MTG_Pistol_Fire.kiteasset";
        if (!std::filesystem::exists(ctrlPath) || !std::filesystem::exists(mtgPath)) {
            std::cout << "  (skipped: sample assets missing)\n";
            return;
        }
        const std::filesystem::path prevAssetDir = FileSystem::GetAssetDirectory();
        FileSystem::SetAssetDirectory(contentDir);

        auto toSlash = [](const std::filesystem::path& p) { return p.generic_string(); };
        auto toBackslash = [](const std::filesystem::path& p) {
            std::string s = p.generic_string();
            std::replace(s.begin(), s.end(), '/', '\\');
            return s;
        };

        std::string err;
        auto progA = LoadCompiledControllerProgram(toSlash(ctrlPath), nullptr, {}, &err);
        Check(progA != nullptr, "LoadCompiledControllerProgram (/) succeeded");
        if (!progA && !err.empty()) std::cerr << "  ctrl err: " << err << "\n";
        auto progB = LoadCompiledControllerProgram(toBackslash(ctrlPath), nullptr, {}, &err);
        Check(progB != nullptr, "LoadCompiledControllerProgram (\\) succeeded");
        Check(progA && progB && progA.get() == progB.get(),
              "LoadCompiledControllerProgram returns identical cached pointer across / and \\ paths");

        auto mtgA = LoadAnimationMontageResource(toSlash(mtgPath), nullptr, {}, &err);
        Check(mtgA != nullptr, "LoadAnimationMontageResource (/) succeeded");
        if (!mtgA && !err.empty()) std::cerr << "  mtg err: " << err << "\n";
        auto mtgB = LoadAnimationMontageResource(toBackslash(mtgPath), nullptr, {}, &err);
        Check(mtgB != nullptr, "LoadAnimationMontageResource (\\) succeeded");
        Check(mtgA && mtgB && mtgA.get() == mtgB.get(),
              "LoadAnimationMontageResource returns identical cached pointer across / and \\ paths");

        // Clear cache and confirm reload succeeds cleanly
        progA.reset();
        progB.reset();
        mtgA.reset();
        mtgB.reset();
        AnimationResourceCache::Get().Clear();
        auto progC = LoadCompiledControllerProgram(toSlash(ctrlPath), nullptr, {}, &err);
        auto mtgC = LoadAnimationMontageResource(toSlash(mtgPath), nullptr, {}, &err);
        Check(progC != nullptr && mtgC != nullptr,
              "Reload after AnimationResourceCache::Clear() succeeds cleanly");

        FileSystem::SetAssetDirectory(prevAssetDir);
    }

    void TestAnimBinSidecarLosslessAndCacheInvalidation() {
        std::cout << "[M59] AnimationClip .animbin sidecar: bit-exact round-trip & cache invalidation\n";
        const std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "kite_animbin_test";
        std::error_code ec;
        std::filesystem::remove_all(tempDir, ec);
        std::filesystem::create_directories(tempDir, ec);

        const std::filesystem::path prevAssetDir = FileSystem::GetAssetDirectory();
        FileSystem::SetAssetDirectory(tempDir);

        auto rig = BuildTestRig();
        AnimationClipDefinition def;
        def.SchemaVersion = 1;
        def.Id = "anim-test-kabn-1";
        def.Name = "KabnTestClip";
        def.CompatibilitySignature = SkeletonDefinition::ComputeSignature(rig->GetBones());
        def.Duration = 1.0f;
        def.FrameRate = 30.0f;

        AnimationChannel rootCh;
        rootCh.BoneName = "Root";
        rootCh.BoneIndex = 0;
        rootCh.PositionsInterpolation = AnimationInterpolation::Linear;
        rootCh.RotationsInterpolation = AnimationInterpolation::Linear;
        rootCh.ScalesInterpolation = AnimationInterpolation::Linear;
        rootCh.Positions.push_back({ 0.0f, glm::vec3(-0.1234567f, 0.5f, 1.25f), glm::vec4(0), glm::vec4(0) });
        rootCh.Positions.push_back({ 0.5f, glm::vec3(0.3333333f, 0.75f, -2.5f), glm::vec4(0), glm::vec4(0) });
        rootCh.Rotations.push_back({ 0.0f, glm::normalize(glm::quat(0.9238795f, 0.0f, 0.3826834f, 0.0f)), glm::vec4(0), glm::vec4(0) });
        rootCh.Scales.push_back({ 0.0f, glm::vec3(1.0f, 1.02f, 0.99f), glm::vec4(0), glm::vec4(0) });

        AnimationChannel spineCh;
        spineCh.BoneName = "Spine";
        spineCh.BoneIndex = 2;
        spineCh.PositionsInterpolation = AnimationInterpolation::CubicSpline;
        spineCh.Positions.push_back({ 0.0f, glm::vec3(0.0f, 0.35f, 0.0f), glm::vec4(0.1f, -0.2f, 0.3f, 0.0f), glm::vec4(-0.4f, 0.5f, 0.6f, 0.0f) });
        spineCh.Positions.push_back({ 1.0f, glm::vec3(0.05f, 0.36f, -0.02f), glm::vec4(0.0f, 0.1f, -0.1f, 0.0f), glm::vec4(0.2f, 0.0f, 0.1f, 0.0f) });
        def.Channels = { rootCh, spineCh };

        def.Events.push_back({ "ev-1", "Footstep", 0.25f, "left", 1.5f, 2, "Root" });
        def.SyncMarkers.push_back({ "mk-1", "LeftFootDown", 0.5f });
        def.RootMotion.Mode = RootMotionMode::LocomotionBone;
        def.RootMotion.LocomotionBone = "Root";
        def.RootMotion.ExtractTranslationZ = true;
        AnimationFloatCurve curve;
        curve.Id = "cv-1";
        curve.Name = "Distance";
        curve.Keys.push_back({ 0.0f, 0.0f, glm::vec4(0), glm::vec4(0) });
        curve.Keys.push_back({ 1.0f, 2.5f, glm::vec4(0), glm::vec4(0) });
        def.Curves.push_back(std::move(curve));

        const std::filesystem::path clipPath = tempDir / "KabnTestClip.kiteasset";
        const std::filesystem::path binPath = tempDir / "KabnTestClip.animbin";
        std::string err;
        Check(AnimationAssetCodec::SaveAnimationClipWithSidecar(clipPath.string(), def, &err),
              "SaveAnimationClipWithSidecar succeeded");
        Check(std::filesystem::exists(binPath), ".animbin sidecar file created");

        const std::string textContent = FileSystem::ReadTextFile(clipPath.string());
        Check(textContent.find("channelDataRef:") != std::string::npos,
              "Lean .kiteasset contains channelDataRef");
        Check(textContent.find("PosKey {") == std::string::npos,
              "Lean .kiteasset omits inline PosKey blocks");

        AnimationClipDefinition loaded;
        Check(AnimationAssetCodec::LoadAnimationClip(clipPath.string(), loaded, &err),
              "LoadAnimationClip reads .kiteasset + .animbin");
        Check(loaded.Channels.size() == 2u, "Loaded channel count matches");
        if (loaded.Channels.size() == 2u) {
            const auto& r0 = loaded.Channels[0].Positions[0];
            const auto& s0 = loaded.Channels[1].Positions[0];
            Check(std::memcmp(&r0.Value, &rootCh.Positions[0].Value, sizeof(glm::vec3)) == 0,
                  "Linear PosKey value is bit-exact after KABN round-trip");
            Check(std::memcmp(&loaded.Channels[0].Rotations[0].Value, &rootCh.Rotations[0].Value, sizeof(glm::quat)) == 0,
                  "RotKey quat is bit-exact after KABN round-trip");
            Check(std::memcmp(&s0.InTangent, &spineCh.Positions[0].InTangent, sizeof(glm::vec4)) == 0 &&
                  std::memcmp(&s0.OutTangent, &spineCh.Positions[0].OutTangent, sizeof(glm::vec4)) == 0,
                  "CubicSpline tangents are bit-exact after KABN round-trip");
        }
        Check(loaded.Events.size() == 1u && loaded.Events[0].Name == "Footstep" &&
              loaded.SyncMarkers.size() == 1u && loaded.SyncMarkers[0].Name == "LeftFootDown" &&
              loaded.Curves.size() == 1u && loaded.Curves[0].Name == "Distance" &&
              loaded.RootMotion.ExtractTranslationZ,
              "Metadata (Events, SyncMarkers, Curves, RootMotion) preserved in lean .kiteasset");

        // Verify LoadAnimationClipResource invalidates RAM/KTDC cache when .animbin changes
        auto res1 = LoadAnimationClipResource(clipPath.string(), rig, {}, &err);
        Check(res1 != nullptr, "Initial LoadAnimationClipResource succeeded");
        if (res1) {
            AnimationPose p1;
            Check(res1->SamplePose(0.0f, *rig, p1), "Initial SamplePose succeeded");
            Check(std::abs(p1.Transforms[0].Translation.x - (-0.1234567f)) < 0.01f,
                  "Initial sampled Root.x matches original .animbin");

            def.Channels[0].Positions[0].Value.x = 4.5f;
            def.Channels[0].Positions.push_back({ 0.75f, glm::vec3(4.5f, 0.5f, 0.0f), glm::vec4(0), glm::vec4(0) });
            Check(AnimationAssetCodec::SaveAnimationClipWithSidecar(clipPath.string(), def, &err),
                  "Updated SaveAnimationClipWithSidecar succeeded");

            auto res2 = LoadAnimationClipResource(clipPath.string(), rig, {}, &err);
            Check(res2 != nullptr, "Reloaded LoadAnimationClipResource succeeded");
            if (res2) {
                AnimationPose p2;
                Check(res2->SamplePose(0.0f, *rig, p2), "Reloaded SamplePose succeeded");
                Check(std::abs(p2.Transforms[0].Translation.x - 4.5f) < 0.05f,
                      "LoadAnimationClipResource invalidated cache after .animbin edit");
            }
        }

        FileSystem::SetAssetDirectory(prevAssetDir);
        std::filesystem::remove_all(tempDir, ec);
    }

    void TestMeshBinSidecarLosslessAndCacheInvalidation() {
        std::cout << "[M59] StaticMesh .meshbin sidecar: bit-exact round-trip & cache invalidation\n";
        const std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "kite_meshbin_test";
        std::error_code ec;
        std::filesystem::remove_all(tempDir, ec);
        std::filesystem::create_directories(tempDir, ec);

        KiteMeshSource src;
        src.Name = "MeshBinTest";
        src.PatternMode = 2;
        src.TileScale = 3.25f;
        src.ColorPrimary = { 0.2f, 0.4f, 0.6f, 1.0f };
        src.ColorSecondary = { 0.8f, 0.7f, 0.5f, 1.0f };
        src.BoundingSize = { 2.5f, 1.25f, 3.0f };
        src.HalfExtent = src.BoundingSize * 0.5f;
        src.Vertices = {
            { -0.1234567f, 0.0f, 1.2345678f },
            { 1.5f, 0.25f, -0.3333333f },
            { 0.0f, 1.125f, 0.75f }
        };
        src.Normals = {
            { 0.0f, 0.0f, 1.0f },
            { 0.0f, 1.0f, 0.0f },
            { 1.0f, 0.0f, 0.0f }
        };
        src.UVs = {
            { 0.0f, 0.0f },
            { 0.5f, 0.25f },
            { 1.0f, 1.0f }
        };
        src.Indices = { 0u, 1u, 2u };

        const std::filesystem::path meshPath = tempDir / "MeshBinTest.kiteasset";
        const std::filesystem::path binPath = tempDir / "MeshBinTest.meshbin";
        Check(AssetSerializer::SaveToKiteTextWithSidecar(meshPath, src), "SaveToKiteTextWithSidecar succeeded");
        Check(std::filesystem::exists(binPath), ".meshbin sidecar file created");
        const std::string textContent = FileSystem::ReadTextFile(meshPath);
        Check(textContent.find("geometryRef: \"MeshBinTest.meshbin\"") != std::string::npos,
              "Lean mesh .kiteasset contains sibling geometryRef");
        Check(textContent.find("vertices: [") == std::string::npos,
              "Lean mesh .kiteasset omits inline vertices block");

        KiteMeshSource loaded;
        Check(AssetSerializer::LoadFromKiteText(meshPath, loaded), "LoadFromKiteText reads .kiteasset + .meshbin");
        Check(loaded.Vertices.size() == 3u && loaded.Normals.size() == 3u &&
              loaded.UVs.size() == 3u && loaded.Indices.size() == 3u,
              "Loaded mesh counts match");
        if (loaded.Vertices.size() == 3u && loaded.Normals.size() == 3u && loaded.UVs.size() == 3u && loaded.Indices.size() == 3u) {
            Check(std::memcmp(loaded.Vertices.data(), src.Vertices.data(), src.Vertices.size() * sizeof(glm::vec3)) == 0,
                  ".meshbin vertices are bit-exact");
            Check(std::memcmp(loaded.Normals.data(), src.Normals.data(), src.Normals.size() * sizeof(glm::vec3)) == 0,
                  ".meshbin normals are bit-exact");
            Check(std::memcmp(loaded.UVs.data(), src.UVs.data(), src.UVs.size() * sizeof(glm::vec2)) == 0,
                  ".meshbin UVs are bit-exact");
            Check(std::memcmp(loaded.Indices.data(), src.Indices.data(), src.Indices.size() * sizeof(u32)) == 0,
                  ".meshbin indices are bit-exact");
        }
        Check(loaded.Name == "MeshBinTest" && loaded.PatternMode == 2 &&
              std::abs(loaded.TileScale - 3.25f) < 1e-4f,
              "Mesh metadata preserved in lean .kiteasset");

        // Verify LoadMesh invalidates .cache/*.kitebin when .meshbin is updated after cache
        auto lm1 = AssetSerializer::LoadMesh(meshPath);
        Check(lm1.Success && std::abs(lm1.SourceData.Vertices[0].x - (-0.1234567f)) < 1e-5f,
              "Initial LoadMesh returns original .meshbin vertex");

        src.Vertices[0].x = 9.25f;
        std::vector<uint8_t> newBinBytes;
        Check(AssetSerializer::EncodeMeshGeometryBinary(src, newBinBytes), "Re-encode updated .meshbin succeeded");
        Check(FileSystem::WriteBinaryFileAtomically(binPath.string(), newBinBytes.data(), newBinBytes.size()),
              "Overwrite updated .meshbin succeeded");
        const auto cachePath = AssetSerializer::GetCachePathFor(meshPath);
        const auto cacheTime = std::filesystem::last_write_time(cachePath, ec);
        if (!ec) {
            std::filesystem::last_write_time(binPath, cacheTime + std::chrono::seconds(2), ec);
        }
        auto lm2 = AssetSerializer::LoadMesh(meshPath);
        Check(lm2.Success && !lm2.LoadedFromCache && std::abs(lm2.SourceData.Vertices[0].x - 9.25f) < 1e-5f,
              "LoadMesh invalidated .cache/*.kitebin when sibling .meshbin became newer");

        std::filesystem::remove_all(tempDir, ec);
    }

    void TestRapidWASDAndInertializationOvershoot(const std::shared_ptr<const CompiledControllerProgram>& lyraProg) {
        std::cout << "[Test] TestRapidWASDAndInertializationOvershoot\n";

        // 1. Verify inertialization never overshoots past target when outgoing clip has extreme velocity.
        {
            auto skel = std::make_shared<Skeleton>("InertialTestSkel");
            {
                Bone rootBone;
                rootBone.Name = "root";
                rootBone.ParentID = -1;
                rootBone.LocalTransform = glm::mat4(1.0f);
                rootBone.InverseBindMatrix = glm::mat4(1.0f);
                rootBone.HasExplicitBindTRS = true;
                rootBone.BindTranslation = glm::vec3(0.0f);
                rootBone.BindRotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
                rootBone.BindScale = glm::vec3(1.0f);
                skel->AddBone(rootBone);
                skel->RebuildDerivedData();
            }
            Check(skel != nullptr && skel->GetBoneCount() == 1u, "Build inertialization test skeleton");

            if (skel) {
                auto clipA = std::make_shared<AnimationClip>("FastDown", 1.0f, 30.0f);
                {
                    AnimationChannel ch;
                    ch.BoneName = "root";
                    ch.PositionsInterpolation = AnimationInterpolation::Linear;
                    ch.RotationsInterpolation = AnimationInterpolation::Linear;
                    ch.Positions = {
                        { 0.0f, glm::vec3(2.0f, 0.0f, 0.0f) },
                        { 0.25f, glm::vec3(0.2f, 0.0f, 0.0f) },
                        { 1.0f, glm::vec3(-5.2f, 0.0f, 0.0f) }
                    };
                    ch.Rotations = { { 0.0f, glm::quat(1.0f, 0.0f, 0.0f, 0.0f) } };
                    ch.Scales = { { 0.0f, glm::vec3(1.0f) } };
                    clipA->AddChannel(ch);
                }
                auto clipB = std::make_shared<AnimationClip>("RestZero", 1.0f, 30.0f);
                {
                    AnimationChannel ch;
                    ch.BoneName = "root";
                    ch.PositionsInterpolation = AnimationInterpolation::Linear;
                    ch.RotationsInterpolation = AnimationInterpolation::Linear;
                    ch.Positions = { { 0.0f, glm::vec3(0.0f) }, { 1.0f, glm::vec3(0.0f) } };
                    ch.Rotations = { { 0.0f, glm::quat(1.0f, 0.0f, 0.0f, 0.0f) } };
                    ch.Scales = { { 0.0f, glm::vec3(1.0f) } };
                    clipB->AddChannel(ch);
                }

                AnimatorControllerDefinition def;
                def.Id = "ctrl-overshoot-test";
                def.Name = "OvershootTest";
                def.CompatibilitySignature = SkeletonDefinition::ComputeSignature(skel->GetBones());

                ParameterDefinition pSwitch;
                pSwitch.Id = "p-go";
                pSwitch.Name = "Go";
                pSwitch.Type = AnimatorParameterType::Bool;
                pSwitch.Default = false;
                def.Parameters.push_back(pSwitch);

                StateDefinition stA;
                stA.Id = "st-a";
                stA.Name = "A";
                stA.NodeType = AnimationNodeType::Clip;
                stA.MotionAssetRef = "clip://fast-down";
                stA.Loop = true;

                StateDefinition stB;
                stB.Id = "st-b";
                stB.Name = "B";
                stB.NodeType = AnimationNodeType::Clip;
                stB.MotionAssetRef = "clip://rest-zero";
                stB.Loop = true;

                def.EntryStateId = stA.Id;
                def.States.push_back(stA);
                def.States.push_back(stB);

                TransitionDefinition tr;
                tr.Id = "tr-a-to-b";
                tr.FromState = stA.Id;
                tr.ToState = stB.Id;
                tr.CrossfadeSeconds = 0.20f;
                tr.BlendMode = TransitionBlendMode::Inertialize;
                ConditionDefinition cond;
                cond.Parameter = pSwitch.Id;
                cond.Operator = ConditionOperator::IsTrue;
                tr.AllConditions.push_back(cond);
                def.Transitions.push_back(tr);

                std::unordered_map<std::string, std::shared_ptr<const AnimationClip>> clips;
                clips["clip://fast-down"] = clipA;
                clips["clip://rest-zero"] = clipB;

                std::string cErr;
                auto prog = CompiledControllerProgram::Compile(def, skel, clips, &cErr);
                Check(prog != nullptr, "Compile inertialization overshoot test controller");
                if (prog) {
                    AnimatorInstanceState inst;
                    inst.Initialize(prog);
                    for (int i = 0; i < 15; ++i) {
                        inst.StepFixed(1.0f / 60.0f);
                    }
                    const float xStart = inst.GetCurrentPose().Transforms[0].Translation.x;
                    Check(xStart > 0.05f, "Outgoing FastDown pose starts strictly above 0 before transition");

                    inst.SetBool("Go", true);
                    float minX = xStart;
                    float maxX = xStart;
                    for (int i = 0; i < 15; ++i) {
                        inst.StepFixed(1.0f / 60.0f);
                        const float curX = inst.GetCurrentPose().Transforms[0].Translation.x;
                        Check(std::isfinite(curX), "Inertialized translation stays finite");
                        minX = std::min(minX, curX);
                        maxX = std::max(maxX, curX);
                    }
                    std::cout << "  [Inertial] xStart=" << xStart << " minX=" << minX << " maxX=" << maxX << "\n";
                    Check(minX >= -1e-4f, "Inertialized transition must not overshoot below target 0.0");
                    Check(maxX <= xStart + 1e-4f, "Inertialized transition must not overshoot above start x0");
                }
            }
        }

        // 2. Rapid WASD cardinal switching inside Lyra_Manny_Controller Cycle.
        if (!lyraProg || !lyraProg->Rig) {
            std::cout << "  [SKIP] Lyra program unavailable for rapid WASD test\n";
            return;
        }
        const int pelvisIdx = lyraProg->Rig->FindBoneIndex("pelvis");
        Check(pelvisIdx >= 0, "Lyra skeleton must contain pelvis bone");
        if (pelvisIdx < 0) return;

        auto allSkinningFinite = [](const AnimatorInstanceState& inst) {
            for (const auto& m : inst.GetSkinningMatrices()) {
                for (int c = 0; c < 4; ++c) {
                    for (int r = 0; r < 4; ++r) {
                        if (!std::isfinite(m[c][r])) return false;
                    }
                }
            }
            return true;
        };
        auto quatDeltaDeg = [](const glm::quat& a, const glm::quat& b) {
            const float d = std::min(1.0f, std::abs(glm::dot(glm::normalize(a), glm::normalize(b))));
            return glm::degrees(2.0f * std::acos(d));
        };

        {
            AnimatorInstanceState inst;
            inst.Initialize(lyraProg);
            inst.SetBool("IsMoving", true);
            inst.SetFloat("StrafeSpeed", 0.0f);
            inst.SetFloat("ForwardSpeed", 3.0f);
            Check(inst.SetCurrentState("Cycle", 0.0f), "Enter Cycle for rapid WASD test");
            for (int i = 0; i < 6; ++i) {
                inst.StepFixed(1.0f / 60.0f);
            }

            float maxPelvisDeltaDeg = 0.0f;
            const glm::vec2 dirs[] = {
                { 3.0f, 0.0f },
                { -3.0f, 0.0f },
                { 0.0f, -3.0f },
                { 0.0f, 3.0f }
            };
            for (const glm::vec2& d : dirs) {
                const glm::quat qPrev = inst.GetCurrentPose().Transforms[static_cast<size_t>(pelvisIdx)].Rotation;
                inst.SetFloat("StrafeSpeed", d.x);
                inst.SetFloat("ForwardSpeed", d.y);
                inst.StepFixed(1.0f / 60.0f);
                Check(inst.GetCurrentStateName() == "Cycle", "Rapid cardinal switch stays inside Cycle");
                Check(inst.IsInertializing(), "Abrupt cardinal jump inside Cycle must trigger inertialization");
                Check(allSkinningFinite(inst), "Skinning matrices finite on cardinal switch tick");
                const glm::quat qCur = inst.GetCurrentPose().Transforms[static_cast<size_t>(pelvisIdx)].Rotation;
                maxPelvisDeltaDeg = std::max(maxPelvisDeltaDeg, quatDeltaDeg(qPrev, qCur));

                glm::quat qLast = qCur;
                for (int k = 0; k < 4; ++k) {
                    inst.StepFixed(1.0f / 60.0f);
                    Check(allSkinningFinite(inst), "Skinning matrices finite during rapid WASD follow-through");
                    const glm::quat qNext = inst.GetCurrentPose().Transforms[static_cast<size_t>(pelvisIdx)].Rotation;
                    maxPelvisDeltaDeg = std::max(maxPelvisDeltaDeg, quatDeltaDeg(qLast, qNext));
                    qLast = qNext;
                }
            }
            std::cout << "  [RapidWASD] maxPelvisDeltaDeg=" << maxPelvisDeltaDeg << " deg\n";
            Check(maxPelvisDeltaDeg < 20.0f,
                  "Rapid cardinal switching inside Cycle must keep per-tick pelvis delta < 20 deg");
        }

        // 3. Smooth Walk -> Jog along the same axis must NOT trigger spurious inertialization.
        {
            AnimatorInstanceState inst;
            inst.Initialize(lyraProg);
            inst.SetBool("IsMoving", true);
            inst.SetFloat("StrafeSpeed", 0.0f);
            inst.SetFloat("ForwardSpeed", 3.0f);
            Check(inst.SetCurrentState("Cycle", 0.0f), "Enter Cycle for Walk->Jog blend test");
            for (int i = 0; i < 6; ++i) {
                inst.StepFixed(1.0f / 60.0f);
            }
            Check(!inst.IsInertializing(), "Steady Walk Cycle is not inertializing before speed ramp");
            for (float spd : { 4.4f, 4.6f, 6.0f }) {
                inst.SetFloat("ForwardSpeed", spd);
                inst.StepFixed(1.0f / 60.0f);
                Check(!inst.IsInertializing(),
                      "Smooth Walk->Jog ramp along same axis must not trigger spurious inertialization");
                Check(allSkinningFinite(inst), "Skinning matrices finite during Walk->Jog ramp");
            }
        }
    }

} // namespace

int main(int argc, char** argv) {
    int actors = 32;
    int frames = 10;
    for (int i = 1; i < argc; ++i) {
        const std::string arg(argv[i]);
        if (arg == "--actors" && i + 1 < argc) actors = std::max(1, std::atoi(argv[++i]));
        else if (arg == "--frames" && i + 1 < argc) frames = std::max(1, std::atoi(argv[++i]));
    }

    TestStateAliasCodecAndFlattening();
    TestConduitContractionAndCycleRejection();
    TestWave1EditorAuthoringAndCanvas();
    TestSubStateMachineMultiLevelFlattening();
    TestSubStateMachineCycleAndGrouping();
    TestVisualPoseGraphCanvasAndDAGCompile();
    TestAssetLinterA011ToA014();
    TestLiveBreadcrumbTracing();
    std::shared_ptr<const CompiledControllerProgram> lyraProg;
    TestLyraHierarchicalShowcase(lyraProg);
    TestDistanceMatchingRuntimeAndLyra(lyraProg);
    TestRapidWASDAndInertializationOvershoot(lyraProg);
    TestLyraPistolLinkedTurnStateTracking(lyraProg);
    TestAnimationResourceCacheControllersAndMontages();
    TestAnimBinSidecarLosslessAndCacheInvalidation();
    TestMeshBinSidecarLosslessAndCacheInvalidation();
    TestCrowdParityBenchmark(actors, frames);

    if (g_Failures > 0) {
        std::cerr << "\nKiteM59AnimatorArchitectureTests FAILED with " << g_Failures << " failure(s).\n";
        return 1;
    }
    std::cout << "\nKiteM59AnimatorArchitectureTests PASSED (Waves 1-4).\n";
    return 0;
}
