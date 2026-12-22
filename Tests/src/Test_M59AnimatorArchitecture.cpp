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

} // namespace

int main() {
    TestStateAliasCodecAndFlattening();
    TestConduitContractionAndCycleRejection();
    TestWave1EditorAuthoringAndCanvas();

    if (g_Failures > 0) {
        std::cerr << "\nKiteM59AnimatorArchitectureTests FAILED with " << g_Failures << " failure(s).\n";
        return 1;
    }
    std::cout << "\nKiteM59AnimatorArchitectureTests PASSED (Wave 1).\n";
    return 0;
}
