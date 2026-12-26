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
#include <Kite/ControlRigStudioPanel.hpp>
#include <Kite/RigGraphEditorDocument.hpp>
#include <Kite/Skeleton.hpp>

#include <glm/gtc/matrix_transform.hpp>

#include <cmath>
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
        auto rig = std::make_shared<Skeleton>("M57UIRig");
        const int root = rig->AddBone(MakeBone("Root", -1, { 0.0f, 0.0f, 0.0f }));
        const int pelvis = rig->AddBone(MakeBone("Pelvis", root, { 0.0f, 1.0f, 0.0f }));
        const int upperL = rig->AddBone(MakeBone("UpperArm_L", pelvis, { -0.2f, 0.4f, 0.0f }));
        rig->AddBone(MakeBone("Hand_L", upperL, { -0.3f, 0.0f, 0.0f }));
        const int upperR = rig->AddBone(MakeBone("UpperArm_R", pelvis, { 0.2f, 0.4f, 0.0f }));
        rig->AddBone(MakeBone("Hand_R", upperR, { 0.3f, 0.0f, 0.0f }));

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

    void TestRigGraphDocumentUndoRedo() {
        RigGraphEditorDocument doc;
        doc.NewDocument("UndoTest");
        Check(!doc.IsDirty() && !doc.CanUndo(), "Fresh doc is clean with empty undo");

        Check(doc.Modify("Add Node", [](RigGraphDefinition& d) {
            RigGraphNodeDefinition n;
            n.Id = "n1";
            n.OpCode = RigGraphOpCode::GetBoneLocal;
            n.PrimaryBone = "Root";
            d.Nodes.push_back(n);
            return true;
        }), "Modify adds node");
        Check(doc.IsDirty() && doc.CanUndo() && doc.GetDefinition().Nodes.size() == 1u, "Doc dirty and undoable");

        Check(doc.Undo() && !doc.IsDirty() && doc.GetDefinition().Nodes.empty() && doc.CanRedo(), "Undo restores clean state");
        Check(doc.Redo() && doc.IsDirty() && doc.GetDefinition().Nodes.size() == 1u, "Redo reapplies change");

        // Coalesced transaction
        Check(doc.BeginTransaction(), "BeginTransaction");
        doc.GetTransactionCandidate()->Nodes[0].EditorPos = glm::vec2(50.0f, 60.0f);
        doc.GetTransactionCandidate()->Nodes[0].EditorPos = glm::vec2(120.0f, 90.0f);
        Check(doc.CommitTransaction("Drag Node"), "CommitTransaction");
        Check(doc.GetUndoCount() == 2u, "Coalesced drag is single undo entry");
        Check(std::abs(doc.GetDefinition().Nodes[0].EditorPos.x - 120.0f) < 1e-4f, "Committed pos preserved");
        Check(doc.Undo() && std::abs(doc.GetDefinition().Nodes[0].EditorPos.x) < 1e-4f, "Undo reverts coalesced drag");
    }

    void TestPanelControlsCanvasAndDiagnostics() {
        const std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "kite_m57_ui_test";
        std::filesystem::create_directories(tempDir);

        auto rig = BuildRig();
        SkeletonDefinition skelDef;
        skelDef.Id = "skel_m57_ui";
        skelDef.Name = "M57UIRig";
        skelDef.CompatibilitySignature = SkeletonDefinition::ComputeSignature(rig->GetBones());
        skelDef.Bones = rig->GetBones();
        const auto skelPath = tempDir / "ui_rig.kiteasset";
        Check(AnimationAssetCodec::SaveSkeleton(skelPath.string(), skelDef), "Save UI test skeleton");

        ControlRigStudioPanel panel;
        Check(panel.SetTargetSkeletonPath(skelPath), "Set target skeleton in ControlRigStudioPanel");
        panel.NewDocument("UIControlRig");

        std::string err;
        Check(panel.CreateRigControlFromBone("Hand_L", &err), "CreateRigControlFromBone Hand_L");
        Check(panel.MirrorRigControlDefinition("ctrl_Hand_L", &err), "MirrorRigControlDefinition L->R");
        Check(panel.RigGraphDefinitionRef().Controls.size() == 2u, "2 controls after mirror");
        Check(panel.RigGraphDefinitionRef().Controls[1].Name == "ctrl_Hand_R", "Mirrored control named ctrl_Hand_R");
        Check(panel.RigGraphDefinitionRef().Controls[1].OffsetTransform.Translation.x > 0.0f, "Mirrored X offset flipped");

        RigNullDefinition nullDef;
        nullDef.Name = "PelvisSpace";
        nullDef.ParentBone = "Pelvis";
        Check(panel.AddRigNull(nullDef, &err), "AddRigNull");
        Check(panel.RigGraphDefinitionRef().Nulls.size() == 1u, "Null added");

        // Add Forward nodes and wire them.
        panel.SetActiveRigSolveTab(0);
        RigGraphNodeDefinition nGet;
        nGet.Id = "get_hl";
        nGet.OpCode = RigGraphOpCode::GetControl;
        nGet.ControlName = "ctrl_Hand_L";
        Check(panel.AddRigGraphNode(nGet, &err), "Add GetControl node");

        RigGraphNodeDefinition nSet;
        nSet.Id = "set_hl";
        nSet.OpCode = RigGraphOpCode::SetBoneModel;
        nSet.PrimaryBone = "Hand_L";
        Check(panel.AddRigGraphNode(nSet, &err), "Add SetBoneModel node");

        Check(panel.ConnectRigGraphNodes("get_hl", "set_hl", false, &err), "Connect get_hl -> set_hl");
        Check(!panel.ConnectRigGraphNodes("set_hl", "get_hl", false, &err), "Reject cycle set_hl -> get_hl");

        const NodeCanvasModel fwdModel = panel.BuildRigGraphCanvasModel();
        Check(fwdModel.Nodes.size() == 2u && fwdModel.Wires.size() == 1u, "Canvas model built with 2 nodes and 1 wire");
        Check(fwdModel.Catalog.size() == 31u, "Canvas catalog exposes all 31 opcodes");

        Check(panel.CompilePreviewRigGraph(&err), "CompilePreviewRigGraph succeeds");
        Check(panel.UpdatePreviewPose(), "UpdatePreviewPose succeeds");

        // Error node badge highlighting.
        RigGraphNodeDefinition badNode;
        badNode.Id = "bad_bone_node";
        badNode.OpCode = RigGraphOpCode::GetBoneLocal;
        badNode.PrimaryBone = "NonExistentBone";
        Check(panel.AddRigGraphNode(badNode, &err), "Add bad bone node");
        Check(!panel.CompilePreviewRigGraph(&err), "Compile detects missing bone");
        const NodeCanvasModel errModel = panel.BuildRigGraphCanvasModel();
        bool foundErrorFlag = false;
        for (const auto& cn : errModel.Nodes) {
            if (cn.HasError && cn.Subtitle == "NonExistentBone") foundErrorFlag = true;
        }
        Check(foundErrorFlag, "Canvas node flagged HasError on compile error");

        // Backward tab isolation.
        panel.SetActiveRigSolveTab(1);
        const NodeCanvasModel bwModel = panel.BuildRigGraphCanvasModel();
        Check(bwModel.Nodes.empty(), "Backward tab initially empty and isolated from Forward");
        panel.SetActiveRigSolveTab(0);
        Check(panel.RemoveRigGraphNode("bad_bone_node", false, &err), "Remove bad node");
        Check(panel.DisconnectRigGraphInput("set_hl", "get_hl", false), "Disconnect wire");
        Check(panel.BuildRigGraphCanvasModel().Wires.empty(), "Wire removed");

        // --- Wave 3: 3D shapes, CPU ray-picking, ApplyControlWorldEdit, Pose Tools & Presets ---
        panel.SetShowControlGizmos(true);
        Check(panel.CompilePreviewRigGraph(&err), "Recompile for Wave 3 gizmos");
        // Test all 5 shape types generate wireframe segments.
        panel.RigGraphDefinitionRef().Controls[0].Shape = RigControlShape::Box;
        panel.RigGraphDefinitionRef().Controls[1].Shape = RigControlShape::Arrow;
        Check(panel.CompilePreviewRigGraph(&err), "Recompile with Box/Arrow shapes");
        std::vector<RenderDebugLine> shapeLines;
        panel.AppendRigControlShapeGizmos(shapeLines);
        Check(shapeLines.size() >= 17u, "3D Control shapes emitted wireframe segments (Box=12 + Arrow=5)");

        // Test CPU projection & picking.
        panel.PreviewViewport().SetSize(640u, 480u);
        panel.PreviewViewport().ResetCamera();
        glm::vec2 normXY(0.0f);
        if (panel.ProjectControlToNormalized("ctrl_Hand_L", normXY)) {
            const ControlRigPickResult pick = panel.PickPreviewControlAtNormalized(normXY.x, normXY.y, 24.0f);
            Check(pick.Hit && pick.ControlName == "ctrl_Hand_L", "CPU ray-picking hit ctrl_Hand_L at projected coords");
        }

        // Test ApplyControlWorldEdit with translation clamping.
        panel.RigGraphDefinitionRef().Controls[0].Limits.ClampTranslation = true;
        panel.RigGraphDefinitionRef().Controls[0].Limits.MinTranslation = glm::vec3(-0.3f);
        panel.RigGraphDefinitionRef().Controls[0].Limits.MaxTranslation = glm::vec3(0.3f);
        Check(panel.CompilePreviewRigGraph(&err), "Recompile with limits");
        const glm::mat4 bigWorld = glm::translate(glm::mat4(1.0f), glm::vec3(50.0f, 50.0f, 50.0f));
        Check(panel.ApplyControlWorldEdit("ctrl_Hand_L", bigWorld), "ApplyControlWorldEdit succeeded");
        const auto* clampedL = panel.PreviewRigControlState().GetValue(*panel.GetCompiledPreviewRigGraph(), "ctrl_Hand_L");
        Check(clampedL && clampedL->Transform.Translation.x <= 0.301f && clampedL->Transform.Translation.y <= 0.301f,
              "ApplyControlWorldEdit clamped control to limits");

        // Test Copy/Paste, Mirror L<->R, Pose Preset, and Reset.
        BoneTransform testPoseL;
        testPoseL.Translation = glm::vec3(0.2f, 0.1f, -0.05f);
        panel.PreviewRigControlState().SetTransform(*panel.GetCompiledPreviewRigGraph(), "ctrl_Hand_L", testPoseL, true);
        panel.CopyRigControlPose();
        Check(panel.SaveRigPosePreset("AimReady", &err), "SaveRigPosePreset");
        panel.MirrorRigControlPose();
        const auto* mirR = panel.PreviewRigControlState().GetValue(*panel.GetCompiledPreviewRigGraph(), "ctrl_Hand_R");
        Check(mirR && std::abs(mirR->Transform.Translation.x - (-0.2f)) < 1e-3f, "MirrorRigControlPose flipped X onto ctrl_Hand_R");
        Check(panel.UndoRigControlPose(), "UndoRigControlPose restored pre-mirror pose");
        panel.ResetAllRigControls();
        Check(panel.ApplyRigPosePreset("AimReady", &err), "ApplyRigPosePreset");
        const auto* restoredL = panel.PreviewRigControlState().GetValue(*panel.GetCompiledPreviewRigGraph(), "ctrl_Hand_L");
        Check(restoredL && std::abs(restoredL->Transform.Translation.x - 0.2f) < 1e-3f, "Pose preset restored ctrl_Hand_L");
        panel.ResetAllRigControls();
        Check(panel.PasteRigControlPose(), "PasteRigControlPose");

        // --- Control Rig 2.1: Mechanical opcodes compile & codec round-trip ---
        RigGraphNodeDefinition nMv; nMv.Id = "mk_v3"; nMv.OpCode = RigGraphOpCode::MakeVec3; nMv.VecA = { 0.1f, 0.2f, 0.3f };
        RigGraphNodeDefinition nBr; nBr.Id = "br_v3"; nBr.OpCode = RigGraphOpCode::BreakVec3; nBr.InputNodeIds = { "mk_v3" };
        RigGraphNodeDefinition nCt; nCt.Id = "cmp_xf"; nCt.OpCode = RigGraphOpCode::ComposeTransform; nCt.InputNodeIds = { "mk_v3" };
        RigGraphNodeDefinition nDt; nDt.Id = "dec_xf"; nDt.OpCode = RigGraphOpCode::DecomposeTransform; nDt.InputNodeIds = { "cmp_xf" };
        RigGraphNodeDefinition nHg; nHg.Id = "hg_l"; nHg.OpCode = RigGraphOpCode::HingeConstraint; nHg.PrimaryBone = "Hand_L"; nHg.ClampMin = -45.0f; nHg.ClampMax = 45.0f;
        Check(panel.AddRigGraphNode(nMv, &err) &&
              panel.AddRigGraphNode(nBr, &err) &&
              panel.AddRigGraphNode(nCt, &err) &&
              panel.AddRigGraphNode(nDt, &err) &&
              panel.AddRigGraphNode(nHg, &err), "Add Control Rig 2.1 mechanical nodes");
        Check(panel.CompilePreviewRigGraph(&err), "CompilePreviewRigGraph with mechanical nodes");

        const auto mechPath = tempDir / "mech_ui_roundtrip.kiteasset";
        Check(AnimationAssetCodec::SaveRigGraph(mechPath.string(), panel.RigGraphDefinitionRef(), &err),
              "SaveRigGraph with Control Rig 2.1 nodes");
        RigGraphDefinition reloaded;
        Check(AnimationAssetCodec::LoadRigGraph(mechPath.string(), reloaded, &err),
              "LoadRigGraph with Control Rig 2.1 nodes");
        bool sawHinge = false, sawCompose = false, sawDecompose = false, sawMakeV = false, sawBreakV = false;
        for (const auto& n : reloaded.Nodes) {
            if (n.OpCode == RigGraphOpCode::HingeConstraint) sawHinge = true;
            if (n.OpCode == RigGraphOpCode::ComposeTransform) sawCompose = true;
            if (n.OpCode == RigGraphOpCode::DecomposeTransform) sawDecompose = true;
            if (n.OpCode == RigGraphOpCode::MakeVec3) sawMakeV = true;
            if (n.OpCode == RigGraphOpCode::BreakVec3) sawBreakV = true;
        }
        Check(sawHinge && sawCompose && sawDecompose && sawMakeV && sawBreakV,
              "All 5 new RigGraphOpCode values round-tripped through DSL codec");

        std::filesystem::remove_all(tempDir);
    }

} // namespace

int main() {
    TestRigGraphDocumentUndoRedo();
    TestPanelControlsCanvasAndDiagnostics();

    if (g_Failures != 0) {
        std::cerr << "KiteM57ControlRigUITests FAILED (" << g_Failures << " failures)\n";
        return 1;
    }
    std::cout << "KiteM57ControlRigUITests PASSED\n";
    return 0;
}
