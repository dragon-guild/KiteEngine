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
#include <Kite/AnimationStudioPanel.hpp>
#include <Kite/ControlRigStudioPanel.hpp>
#include <Kite/RetargetToolPanel.hpp>
#include <Kite/SkeletalPreviewViewport.hpp>
#include <Kite/Skeleton.hpp>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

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

    std::shared_ptr<Skeleton> BuildTestRig() {
        auto rig = std::make_shared<Skeleton>("M58TestRig");
        const int root = rig->AddBone(MakeBone("Root", -1, { 0.0f, 0.0f, 0.0f }));
        const int pelvis = rig->AddBone(MakeBone("Pelvis", root, { 0.0f, 1.0f, 0.0f }));
        const int spine = rig->AddBone(MakeBone("Spine", pelvis, { 0.0f, 0.35f, 0.0f }));
        rig->AddBone(MakeBone("Head", spine, { 0.0f, 0.45f, 0.0f }));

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

    void TestSkeletalPreviewViewportFoundation() {
        auto rig = BuildTestRig();
        std::vector<glm::mat4> bindGlobals;
        rig->ComputeBindPoseGlobalTransforms(bindGlobals);

        SkeletalPreviewViewport vp;
        vp.SetSize(640, 480);
        vp.SetSkeleton(rig);
        vp.FocusBounds(bindGlobals);

        // Camera state & reset
        SkeletalPreviewCameraState camState;
        camState.YawDeg = 75.0f;
        camState.PitchDeg = 22.0f;
        camState.Zoom = 1.5f;
        camState.PanOffset = glm::vec3(0.2f, 0.1f, 0.0f);
        vp.SetCameraState(camState);
        Check(std::abs(vp.GetCameraState().YawDeg - 75.0f) < 1e-4f, "Camera yaw updated");
        Check(std::abs(vp.GetCameraState().Zoom - 1.5f) < 1e-4f, "Camera zoom updated");

        bool syncCalled = false;
        vp.SetCameraSyncCallback([&](const SkeletalPreviewCameraState&) { syncCalled = true; });
        (void)syncCalled;

        vp.ResetCamera();
        Check(std::abs(vp.GetCameraState().YawDeg - 35.0f) < 1e-4f, "Camera reset restores default yaw");

        // Morph weight round-trip
        vp.SetMorphWeight("Blink_L", 0.75f);
        Check(vp.GetMorphWeights().count("Blink_L") == 1u &&
              std::abs(vp.GetMorphWeights().at("Blink_L") - 0.75f) < 1e-4f, "Morph weight stored");
        vp.SetMorphWeight("Blink_L", 0.0f);
        Check(vp.GetMorphWeights().empty(), "Zero morph weight cleared");
        vp.SetMorphWeight("Smile", 0.5f);
        vp.ClearMorphWeights();
        Check(vp.GetMorphWeights().empty(), "ClearMorphWeights empties map");

        // Socket preview world transform
        SkeletalSocketPreviewDesc sock;
        sock.Enabled = true;
        sock.BoneName = "Head";
        sock.LocalPos = glm::vec3(0.0f, 0.2f, 0.0f);
        sock.LocalScale = glm::vec3(1.0f);
        vp.SetSocketPreview(sock);
        glm::mat4 sockWorld(1.0f);
        Check(vp.GetSocketWorldTransform(sockWorld, bindGlobals), "Socket world transform computed");
        Check(std::abs(sockWorld[3].y - 2.0f) < 1e-3f, "Socket sits at Head Y (1.8) + offset (0.2) = 2.0");

        // Bone projection & CPU picking
        glm::vec2 headNorm(0.0f);
        Check(vp.ProjectBoneToNormalized("Head", bindGlobals, headNorm), "ProjectBoneToNormalized(Head)");
        const SkeletalBonePickResult pick = vp.PickBoneAtNormalized(headNorm.x, headNorm.y, bindGlobals, 18.0f);
        Check(pick.Hit && pick.BoneName == "Head", "PickBoneAtNormalized hits Head at projected screen coordinate");

        // FK bone pose overrides
        AnimationPose basePose(rig->GetBoneCount());
        basePose.InitFromSkeletonBindPose(*rig);
        std::vector<glm::mat4> posedGlobals;
        FKBoneOverride spineOv;
        spineOv.RotationDelta = glm::angleAxis(glm::radians(45.0f), glm::vec3(1.0f, 0.0f, 0.0f));
        spineOv.HasRotation = true;
        vp.SetFKBoneOverride("Spine", spineOv);
        Check(vp.HasAnyFKBoneOverrides(), "HasAnyFKBoneOverrides true after Spine rotation");
        Check(vp.ComputePosedGlobalsWithOverrides(basePose, posedGlobals), "ComputePosedGlobalsWithOverrides");
        const int headIdx = rig->FindBoneIndex("Head");
        const glm::vec3 bindHeadPos(bindGlobals[static_cast<size_t>(headIdx)][3]);
        const glm::vec3 posedHeadPos(posedGlobals[static_cast<size_t>(headIdx)][3]);
        Check(glm::length(posedHeadPos - bindHeadPos) > 0.1f, "Rotating Spine FK override moves Head world position");

        vp.ResetBoneOverride("Spine");
        Check(!vp.HasAnyFKBoneOverrides(), "ResetBoneOverride clears Spine");
        vp.SetFKBoneOverride("Pelvis", spineOv);
        vp.ResetAllBoneOverrides();
        Check(!vp.HasAnyFKBoneOverrides(), "ResetAllBoneOverrides clears all overrides");

        // Debug line provider hook
        bool providerCalled = false;
        vp.SetDebugLineProvider([&](std::vector<RenderDebugLine>&) { providerCalled = true; });
        (void)providerCalled;
        std::vector<RenderDebugLine> lines;
        vp.ComputeDebugLines(lines, bindGlobals, "Head", "");
        Check(!lines.empty(), "ComputeDebugLines emits floor grid / socket lines");

        // Background release
        vp.ReleaseResources();
        Check(!vp.IsAllocated(), "ReleaseResources leaves viewport unallocated");
    }

    void TestStudioShellLifecyclesAndMontageRouting() {
        const std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "kite_m58_test";
        std::filesystem::create_directories(tempDir);

        auto rig = BuildTestRig();
        SkeletonDefinition skelDef;
        skelDef.Id = "skel_m58";
        skelDef.Name = "M58TestRig";
        skelDef.CompatibilitySignature = SkeletonDefinition::ComputeSignature(rig->GetBones());
        skelDef.Bones = rig->GetBones();
        const auto skelPath = tempDir / "m58_rig.kiteasset";
        Check(AnimationAssetCodec::SaveSkeleton(skelPath.string(), skelDef), "Save test skeleton");

        // ControlRigStudioPanel shell lifecycle
        RigGraphDefinition rgDef;
        rgDef.SchemaVersion = kRigGraphSchemaVersion;
        rgDef.Id = "rg_m58";
        rgDef.Name = "M58ControlRig";
        rgDef.SkeletonRef = skelPath.string();
        rgDef.CompatibilitySignature = skelDef.CompatibilitySignature;
        const auto rgPath = tempDir / "m58_ctrlrig.kiteasset";
        Check(AnimationAssetCodec::SaveRigGraph(rgPath.string(), rgDef), "Save test RigGraph");

        ControlRigStudioPanel crPanel;
        Check(crPanel.OpenAsset(rgPath), "ControlRigStudioPanel::OpenAsset");
        Check(crPanel.GetWorkspaceTitle() == "M58ControlRig", "ControlRig title matches asset name");
        Check(crPanel.GetCurrentPath().has_value() && *crPanel.GetCurrentPath() == rgPath, "ControlRig path tracked");
        Check(!crPanel.IsDirty(), "ControlRig clean after open");
        const auto rgSaveAsPath = tempDir / "m58_ctrlrig_copy.kiteasset";
        Check(crPanel.SaveDocumentAs(rgSaveAsPath), "ControlRig SaveDocumentAs");
        Check(crPanel.DiscardChanges(), "ControlRig DiscardChanges");
        crPanel.TickBackground();
        Check(!crPanel.PreviewViewport().IsAllocated(), "ControlRig TickBackground keeps viewport unallocated");

        // RetargetToolPanel shell lifecycle
        AnimationRetargetProfileDefinition retDef;
        retDef.Id = "ret_m58";
        retDef.Name = "M58Retarget";
        retDef.SourceSkeletonRef = skelPath.string();
        retDef.TargetSkeletonRef = skelPath.string();
        retDef.SourceRigSignature = skelDef.CompatibilitySignature;
        retDef.TargetRigSignature = skelDef.CompatibilitySignature;
        retDef.SourceRootBoneName = "Root";
        retDef.TargetRootBoneName = "Root";
        RetargetJointMapping rootMap;
        rootMap.MappingId = "map_root";
        rootMap.SourceBoneName = "Root";
        rootMap.TargetBoneName = "Root";
        rootMap.ChainRole = RetargetChainRole::Root;
        rootMap.Required = true;
        retDef.JointMappings.push_back(rootMap);
        const auto retPath = tempDir / "m58_retarget.kiteasset";
        Check(AnimationAssetCodec::SaveRetargetProfile(retPath.string(), retDef), "Save test RetargetProfile");

        RetargetToolPanel retPanel;
        Check(retPanel.OpenAsset(retPath), "RetargetToolPanel::OpenAsset");
        Check(retPanel.GetWorkspaceTitle() == "M58Retarget", "Retarget title matches asset name");
        Check(retPanel.GetStep() == RetargetWizardStep::SourceAndTarget, "Retarget opens at Step 1");
        Check(retPanel.GetCurrentPath().has_value(), "Retarget path tracked");
        Check(!retPanel.IsDirty(), "Retarget clean after open");
        const auto retSaveAsPath = tempDir / "m58_retarget_copy.kiteasset";
        Check(retPanel.SaveDocumentAs(retSaveAsPath), "Retarget SaveDocumentAs");
        Check(retPanel.DiscardChanges(), "Retarget DiscardChanges");
        retPanel.TickBackground();
        Check(!retPanel.SourceViewport().IsAllocated() && !retPanel.TargetViewport().IsAllocated(),
              "Retarget TickBackground releases both viewports");

        // Montage HasOpenAssetPath fix check
        AnimationMontageDefinition mntDef;
        mntDef.Id = "mnt_m58";
        mntDef.Name = "M58ComboMontage";
        mntDef.SkeletonRef = skelPath.string();
        mntDef.CompatibilitySignature = skelDef.CompatibilitySignature;
        mntDef.SlotName = "DefaultSlot";
        const auto mntPath = tempDir / "m58_montage.kiteasset";
        Check(AnimationAssetCodec::SaveAnimationMontage(mntPath.string(), mntDef), "Save test Montage");

        AnimationStudioPanel animPanel;
        Check(animPanel.OpenAsset(mntPath), "AnimationStudioPanel::OpenAsset(Montage)");
        Check(animPanel.HasOpenAssetPath(mntPath), "HasOpenAssetPath returns true for open Montage");
        Check(animPanel.HasOpenAssetPath(skelPath), "HasOpenAssetPath returns true for Montage skeleton");
        Check(animPanel.HasExplicitMontageDocument(), "HasExplicitMontageDocument true after opening Montage");

        // Wave 2 Asset Shelf discovery & in-place clip preview check
        AnimationClipDefinition clipDef;
        clipDef.Id = "clip_m58";
        clipDef.Name = "M58Idle";
        clipDef.SkeletonRef = skelPath.string();
        clipDef.CompatibilitySignature = skelDef.CompatibilitySignature;
        clipDef.Duration = 1.0f;
        clipDef.FrameRate = 30.0f;
        const auto clipPath = tempDir / "m58_idle.kiteasset";
        Check(AnimationAssetCodec::SaveAnimationClip(clipPath.string(), clipDef), "Save test AnimationClip");

        AnimationStudioPanel shelfPanel;
        Check(shelfPanel.OpenAsset(skelPath), "Open skeleton in shelf panel");
        Check(!shelfPanel.HasExplicitClipDocument(), "Opening skeleton does not silently open Clip doc");
        Check(!shelfPanel.HasExplicitControllerDocument(), "Opening skeleton does not silently open Controller doc");
        Check(!shelfPanel.HasExplicitMontageDocument(), "Opening skeleton does not silently open Montage doc");
        Check(shelfPanel.IsAssetShelfVisible(), "Character Asset Browser visible by default");
        Check(!shelfPanel.GetCompatibleClipPaths().empty(), "Discovers compatible Clip");
        Check(!shelfPanel.GetCompatibleMontagePaths().empty(), "Discovers compatible Montage");
        const size_t montageCountBeforeSave = shelfPanel.GetCompatibleMontagePaths().size();
        shelfPanel.NewMontageDocument("FreshSavedMontage");
        const auto freshMontagePath = tempDir / "m58_fresh_montage.kiteasset";
        Check(shelfPanel.SaveMontageDocumentAs(freshMontagePath), "SaveMontageDocumentAs succeeds");
        Check(shelfPanel.GetCompatibleMontagePaths().size() == montageCountBeforeSave + 1u,
              "Saving a Montage auto-refreshes Character Assets shelf");
        shelfPanel.SetMode(AnimationStudioMode::Rig);
        Check(shelfPanel.PreviewClipInPlace(clipPath), "PreviewClipInPlace succeeds in Skeleton mode");
        Check(shelfPanel.GetMode() == AnimationStudioMode::Rig, "PreviewClipInPlace stays in Skeleton mode");
        Check(!shelfPanel.HasExplicitClipDocument(), "PreviewClipInPlace does not create dirty edit doc");
        Check(shelfPanel.GetPreviewedClipName() == "M58Idle", "Previewed clip name tracked");
        shelfPanel.ClearInPlacePreview();
        Check(shelfPanel.GetPreviewedClipName().empty(), "ClearInPlacePreview clears active preview");

        // M58-B1.1 Main Bones smart filter & direct FK keyframing
        Check(AnimationStudioPanel::IsMainAnatomicalBone("pelvis"), "pelvis is main bone");
        Check(AnimationStudioPanel::IsMainAnatomicalBone("upperarm_l"), "upperarm_l is main bone");
        Check(!AnimationStudioPanel::IsMainAnatomicalBone("ik_foot_l"), "ik_foot_l filtered out");
        Check(!AnimationStudioPanel::IsMainAnatomicalBone("vb_curves"), "vb_curves filtered out");
        Check(!AnimationStudioPanel::IsMainAnatomicalBone("lowerarm_twist_01_r"), "twist bone filtered out");
        Check(!AnimationStudioPanel::IsMainAnatomicalBone("FBX_Node_0"), "FBX_Node_0 filtered out");
        Check(shelfPanel.IsRigMainBonesOnly(), "Main Bones filter enabled by default");

        // M58 FK bone override applies live to preview global & skinning matrices without double-application
        const auto skel = shelfPanel.GetSkeleton();
        const int spineIdx = skel->FindBoneIndex("Spine");
        Check(spineIdx >= 0, "Spine bone exists");
        auto getSpineGlobalPos = [&]() {
            AnimationPose p(skel->GetBoneCount());
            if (!shelfPanel.GetPreviewPose(p) || p.Transforms.size() != skel->GetBoneCount()) {
                p.InitFromSkeletonBindPose(*skel);
            }
            std::vector<glm::mat4> g;
            p.ComputeGlobalMatrices(*skel, g);
            return glm::vec3(g[static_cast<size_t>(spineIdx)][3]);
        };
        const glm::vec3 bindSpinePos = getSpineGlobalPos();
        shelfPanel.SetSelectedBoneName("Spine");
        shelfPanel.SetStudioFKBoneOverride("Spine", glm::vec3(0.0f, 0.25f, 0.0f),
            glm::angleAxis(glm::radians(25.0f), glm::vec3(0.0f, 1.0f, 0.0f)), true, true);
        Check(shelfPanel.HasAnyStudioFKBoneOverrides(), "Studio FK override recorded");
        const glm::vec3 movedSpinePos = getSpineGlobalPos();
        Check(std::abs((movedSpinePos.y - bindSpinePos.y) - 0.25f) < 1e-3f,
              "Studio FK translation override immediately moves Spine global matrix");
        const auto movedSkins = shelfPanel.GetPreviewSkinningMatrices();
        Check(movedSkins.size() > static_cast<size_t>(spineIdx) &&
              glm::length(glm::vec3(movedSkins[static_cast<size_t>(spineIdx)][3])) > 0.01f,
              "Studio FK override updates skinning matrices");
        // Re-applying same override must stay idempotent (no double-delta feedback loop)
        shelfPanel.SetStudioFKBoneOverride("Spine", glm::vec3(0.0f, 0.25f, 0.0f),
            glm::angleAxis(glm::radians(25.0f), glm::vec3(0.0f, 1.0f, 0.0f)), true, true);
        const glm::vec3 movedSpinePos2 = getSpineGlobalPos();
        Check(glm::length(movedSpinePos2 - movedSpinePos) < 1e-4f,
              "Studio FK override is idempotent (no delta doubling)");
        // Reset snaps Spine back to exact bind pose position before re-applying for keyframe test
        shelfPanel.ResetAllStudioBoneOverrides();
        Check(!shelfPanel.HasAnyStudioFKBoneOverrides(), "ResetAllStudioBoneOverrides clears overrides");
        const glm::vec3 resetSpinePos = getSpineGlobalPos();
        Check(glm::length(resetSpinePos - bindSpinePos) < 1e-4f,
              "ResetAllStudioBoneOverrides restores exact bind pose global position");
        shelfPanel.SetStudioFKBoneOverride("Spine", glm::vec3(0.0f, 0.25f, 0.0f),
            glm::angleAxis(glm::radians(25.0f), glm::vec3(0.0f, 1.0f, 0.0f)), true, true);
        std::string keyErr;
        Check(shelfPanel.KeySelectedBoneAtCurrentTime(false, &keyErr), "KeySelectedBoneAtCurrentTime succeeds");
        Check(shelfPanel.HasExplicitClipDocument(), "Direct keyframing creates explicit clip document");
        Check(!shelfPanel.HasAnyStudioFKBoneOverrides(), "FK override cleared after keying bone");
        Check(!shelfPanel.ClipDocument().GetDefinition().Channels.empty(), "Bone channel added with keyframes");

        // M58-B1.2 Animator Locomotion Starter template
        AnimationStudioPanel ctrlPanel;
        Check(ctrlPanel.OpenAsset(skelPath), "Open skeleton in controller panel");
        Check(!ctrlPanel.HasExplicitControllerDocument(), "Opening skeleton leaves Controller empty state");
        std::string ctrlErr;
        Check(ctrlPanel.NewLocomotionStarterController("HeroLocomotion", &ctrlErr), "NewLocomotionStarterController succeeds");
        Check(ctrlPanel.HasExplicitControllerDocument(), "Starter marks Controller doc explicit");
        const auto& cDef = ctrlPanel.ControllerDocument().GetDefinition();
        Check(cDef.States.size() == 3u, "Starter creates 3 states (Idle/Walk/Run)");
        Check(cDef.Transitions.size() == 4u, "Starter creates 4 transitions");
        Check(cDef.Parameters.size() == 2u, "Starter creates Speed & IsGrounded params");
        Check(cDef.EntryStateId == "st_idle", "Starter entry state is Idle");
        Check(!cDef.States[0].MotionAssetRef.empty(), "Starter auto-binds compatible M58Idle clip");

        std::error_code ec;
        std::filesystem::remove_all(tempDir, ec);
    }

    void TestControlRigStudioWizardsAndBake() {
        const std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "kite_m58_cr_wizard_test";
        std::filesystem::create_directories(tempDir);

        auto rig = std::make_shared<Skeleton>("M58Humanoid");
        const int root = rig->AddBone(MakeBone("Root", -1, { 0.0f, 0.0f, 0.0f }));
        const int pelvis = rig->AddBone(MakeBone("Pelvis", root, { 0.0f, 1.0f, 0.0f }));
        const int spine = rig->AddBone(MakeBone("Spine", pelvis, { 0.0f, 0.35f, 0.0f }));
        rig->AddBone(MakeBone("Head", spine, { 0.0f, 0.45f, 0.0f }));
        const int uArmL = rig->AddBone(MakeBone("UpperArm_L", spine, { -0.2f, 0.25f, 0.0f }));
        const int lArmL = rig->AddBone(MakeBone("LowerArm_L", uArmL, { -0.25f, 0.0f, 0.0f }));
        rig->AddBone(MakeBone("Hand_L", lArmL, { -0.25f, 0.0f, 0.0f }));
        const int uArmR = rig->AddBone(MakeBone("UpperArm_R", spine, { 0.2f, 0.25f, 0.0f }));
        const int lArmR = rig->AddBone(MakeBone("LowerArm_R", uArmR, { 0.25f, 0.0f, 0.0f }));
        rig->AddBone(MakeBone("Hand_R", lArmR, { 0.25f, 0.0f, 0.0f }));

        const size_t n = rig->GetBoneCount();
        std::vector<glm::mat4> globals(n, glm::mat4(1.0f));
        for (size_t i = 0; i < n; ++i) {
            const auto* b = rig->GetBone(static_cast<int>(i));
            globals[i] = (b->ParentID >= 0) ? (globals[static_cast<size_t>(b->ParentID)] * b->LocalTransform) : b->LocalTransform;
            if (auto* mut = rig->GetBone(static_cast<int>(i))) mut->InverseBindMatrix = glm::inverse(globals[i]);
        }
        rig->RebuildDerivedData();

        SkeletonDefinition skelDef;
        skelDef.Id = "skel_m58_hum";
        skelDef.Name = "M58Humanoid";
        skelDef.CompatibilitySignature = SkeletonDefinition::ComputeSignature(rig->GetBones());
        skelDef.Bones = rig->GetBones();
        const auto skelPath = tempDir / "m58_hum.kiteasset";
        Check(AnimationAssetCodec::SaveSkeleton(skelPath.string(), skelDef), "Save humanoid skeleton");

        ControlRigStudioPanel cr;
        Check(cr.SetTargetSkeletonPath(skelPath), "ControlRig SetTargetSkeletonPath");
        std::string err;
        Check(cr.NewStarterHumanoidIKRig("HumIKRig", &err), "NewStarterHumanoidIKRig succeeds");
        Check(cr.GetCompiledPreviewRigGraph() != nullptr, "Starter Humanoid IK rig compiles");
        Check(cr.RigGraphDefinitionRef().Controls.size() >= 4u, "Starter created Pelvis + Arm L/R IK + Head Aim controls");

        Check(cr.AddTwoBoneIKChainWizard("UpperArm_L", "LowerArm_L", "Hand_L", "ExtraArmL", &err),
              "AddTwoBoneIKChainWizard creates IK chain");
        Check(cr.AddAimConstraintWizard("Head", "ExtraHead", &err),
              "AddAimConstraintWizard creates Aim constraint");
        Check(cr.CompilePreviewRigGraph(&err), "ControlRig recompiles after wizards");

        cr.KeyAllRigControls(0.0f);
        cr.KeyAllRigControls(0.5f);
        std::filesystem::path handedOffPath;
        cr.SetOnOpenInAnimationStudioCallback([&](const std::filesystem::path& p) { handedOffPath = p; });
        const auto outClipPath = tempDir / "hum_baked.kiteasset";
        RigBakeOptions opts;
        opts.ClipName = "HumBaked";
        opts.SkeletonRef = skelPath.string();
        Check(cr.BakeAndOpenInAnimationStudio(outClipPath, opts, &err), "BakeAndOpenInAnimationStudio succeeds");
        Check(std::filesystem::exists(outClipPath), "Baked clip file created on disk");
        Check(handedOffPath == outClipPath, "OnOpenInAnimationStudio callback invoked with baked clip path");

        std::error_code ec;
        std::filesystem::remove_all(tempDir, ec);
    }

    void TestRetargetToolWizardAndBatchBake() {
        const std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "kite_m58_rt_wizard_test";
        std::filesystem::create_directories(tempDir);

        auto srcRig = std::make_shared<Skeleton>("M58SrcRig");
        const int sRoot = srcRig->AddBone(MakeBone("Root", -1, { 0.0f, 0.0f, 0.0f }));
        const int sPelvis = srcRig->AddBone(MakeBone("Pelvis", sRoot, { 0.0f, 1.0f, 0.0f }));
        srcRig->AddBone(MakeBone("Spine", sPelvis, { 0.0f, 0.35f, 0.0f }));
        srcRig->RebuildDerivedData();

        auto tgtRig = std::make_shared<Skeleton>("M58TgtRig");
        const int tRoot = tgtRig->AddBone(MakeBone("Root", -1, { 0.0f, 0.0f, 0.0f }));
        const int tPelvis = tgtRig->AddBone(MakeBone("Pelvis", tRoot, { 0.0f, 1.15f, 0.0f }));
        tgtRig->AddBone(MakeBone("Spine", tPelvis, { 0.0f, 0.40f, 0.0f }));
        tgtRig->RebuildDerivedData();

        SkeletonDefinition srcDef, tgtDef;
        srcDef.Id = "skel_m58_src"; srcDef.Name = "M58SrcRig";
        srcDef.CompatibilitySignature = SkeletonDefinition::ComputeSignature(srcRig->GetBones());
        srcDef.Bones = srcRig->GetBones();
        tgtDef.Id = "skel_m58_tgt"; tgtDef.Name = "M58TgtRig";
        tgtDef.CompatibilitySignature = SkeletonDefinition::ComputeSignature(tgtRig->GetBones());
        tgtDef.Bones = tgtRig->GetBones();

        const auto srcSkelPath = tempDir / "src_rig.kiteasset";
        const auto tgtSkelPath = tempDir / "tgt_rig.kiteasset";
        Check(AnimationAssetCodec::SaveSkeleton(srcSkelPath.string(), srcDef), "Save RT source skeleton");
        Check(AnimationAssetCodec::SaveSkeleton(tgtSkelPath.string(), tgtDef), "Save RT target skeleton");

        auto makeClip = [&](const char* name, const char* filename) {
            AnimationClipDefinition c;
            c.Id = std::string("clip_") + name;
            c.Name = name;
            c.SkeletonRef = srcSkelPath.string();
            c.CompatibilitySignature = srcDef.CompatibilitySignature;
            c.Duration = 0.5f;
            c.FrameRate = 30.0f;
            AnimationChannel ch;
            ch.BoneName = "Pelvis";
            ch.Positions.push_back({ 0.0f, glm::vec3(0.0f, 1.0f, 0.0f) });
            ch.Positions.push_back({ 0.5f, glm::vec3(0.0f, 1.05f, 0.0f) });
            ch.Rotations.push_back({ 0.0f, glm::quat(1.0f, 0.0f, 0.0f, 0.0f) });
            ch.Rotations.push_back({ 0.5f, glm::angleAxis(glm::radians(15.0f), glm::vec3(0.0f, 1.0f, 0.0f)) });
            c.Channels.push_back(ch);
            const auto p = tempDir / filename;
            Check(AnimationAssetCodec::SaveAnimationClip(p.string(), c), "Save RT source clip");
            return p;
        };
        const auto clip1 = makeClip("Walk", "walk.kiteasset");
        const auto clip2 = makeClip("Run", "run.kiteasset");

        RetargetToolPanel rt;
        Check(!rt.IsStep1Ready(), "Retarget Step 1 not ready initially");
        std::string err;
        Check(rt.SetSourceSkeleton(srcSkelPath, &err), "SetSourceSkeleton");
        Check(rt.SetTargetSkeleton(tgtSkelPath, &err), "SetTargetSkeleton");
        Check(rt.IsStep1Ready(), "Retarget Step 1 ready once both skeletons bound");
        Check(rt.SetSourceClip(clip1, &err), "SetSourceClip");

        Check(rt.AutoMapBones(&err) >= 2u, "AutoMapBones maps >= 2 bones");
        Check(rt.IsStep2Ready(), "Retarget Step 2 ready after AutoMapBones");

        BoneTransform refXf;
        refXf.Rotation = glm::angleAxis(glm::radians(10.0f), glm::vec3(0.0f, 0.0f, 1.0f));
        Check(rt.SetReferencePoseOverride(true, "Spine", refXf, &err), "SetReferencePoseOverride");
        Check(rt.Document().GetDefinition().UseExplicitReferencePoses, "Explicit reference poses enabled");
        Check(rt.ClearReferencePoseOverrides(true, &err), "ClearReferencePoseOverrides");
        Check(!rt.Document().GetDefinition().UseExplicitReferencePoses, "Explicit reference poses cleared");

        rt.SetLiveRuntimePreview(true);
        Check(rt.EvaluateLiveRuntimeRetargetPreview(&err) && rt.GetLastRuntimeRetargetTable() != nullptr,
              "EvaluateLiveRuntimeRetargetPreview compiles runtime table");

        const auto singleOut = tempDir / "walk_single.kiteasset";
        const RetargetBakeResult singleRes = rt.BakeTargetClip(singleOut, "WalkSingle", &err);
        Check(singleRes.Success && std::filesystem::exists(singleOut), "Single BakeTargetClip writes file");

        std::filesystem::path openedClip;
        rt.SetOnOpenClipInAnimationStudioCallback([&](const std::filesystem::path& p) { openedClip = p; });
        Check(rt.OpenBakedClipInAnimationStudio(&err) && openedClip == singleOut,
              "OpenBakedClipInAnimationStudio invokes callback with baked clip");

        const auto batchDir = tempDir / "batch_out";
        const auto batchRes = rt.BatchBakeClips({ clip1, clip2 }, batchDir, "_Tgt");
        Check(batchRes.size() == 2u && batchRes[0].Success && batchRes[1].Success,
              "BatchBakeClips succeeds for 2 clips");
        Check(std::filesystem::exists(batchRes[0].OutputClipPath) && std::filesystem::exists(batchRes[1].OutputClipPath),
              "BatchBakeClips output files exist on disk");

        std::error_code ec;
        std::filesystem::remove_all(tempDir, ec);
    }

    void TestFastAssetHeaderPeekAndNoRedundantReload() {
        const std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "kite_m58_fast_peek_test";
        std::error_code ec;
        std::filesystem::remove_all(tempDir, ec);
        std::filesystem::create_directories(tempDir);

        auto rig = std::make_shared<Skeleton>("M58PeekRig");
        const int root = rig->AddBone(MakeBone("Root", -1, { 0.0f, 0.0f, 0.0f }));
        rig->AddBone(MakeBone("Spine", root, { 0.0f, 0.5f, 0.0f }));
        rig->RebuildDerivedData();

        SkeletonDefinition skelDef;
        skelDef.Id = "skel_m58_peek";
        skelDef.Name = "M58PeekRig";
        skelDef.CompatibilitySignature = SkeletonDefinition::ComputeSignature(rig->GetBones());
        skelDef.Bones = rig->GetBones();
        const auto skelPath = tempDir / "peek_skel.kiteasset";
        Check(AnimationAssetCodec::SaveSkeleton(skelPath.string(), skelDef), "Save peek skeleton");

        SkeletalMeshDefinition meshDef;
        meshDef.Id = "mesh_m58_peek";
        meshDef.Name = "M58PeekMesh";
        meshDef.SkeletonRef = skelPath.string();
        meshDef.GeometryRef = "peek.skelgeom";
        const auto meshPath = tempDir / "peek_mesh.kiteasset";
        Check(AnimationAssetCodec::SaveSkeletalMesh(meshPath.string(), meshDef), "Save peek skeletal mesh");

        AnimationClipDefinition clipDef;
        clipDef.Id = "clip_m58_peek";
        clipDef.Name = "M58PeekClip";
        clipDef.SkeletonRef = skelPath.string();
        clipDef.CompatibilitySignature = skelDef.CompatibilitySignature;
        clipDef.Duration = 1.0f;
        clipDef.FrameRate = 30.0f;
        const auto clipPath = tempDir / "peek_clip.kiteasset";
        Check(AnimationAssetCodec::SaveAnimationClip(clipPath.string(), clipDef), "Save peek clip");

        AnimationMontageDefinition mntDef;
        mntDef.Id = "mnt_m58_peek";
        mntDef.Name = "M58PeekMontage";
        mntDef.SkeletonRef = skelPath.string();
        mntDef.CompatibilitySignature = skelDef.CompatibilitySignature;
        mntDef.ClipRef = clipPath.string();
        mntDef.SlotName = "DefaultSlot";
        const auto mntPath = tempDir / "peek_montage.kiteasset";
        Check(AnimationAssetCodec::SaveAnimationMontage(mntPath.string(), mntDef), "Save peek montage");

        AnimatorControllerDefinition ctrlDef;
        ctrlDef.Id = "ctrl_m58_peek";
        ctrlDef.Name = "M58PeekCtrl";
        ctrlDef.SkeletonRef = skelPath.string();
        ctrlDef.CompatibilitySignature = skelDef.CompatibilitySignature;
        StateDefinition idle;
        idle.Id = "st_idle";
        idle.Name = "Idle";
        idle.NodeType = AnimationNodeType::Clip;
        idle.MotionAssetRef = clipPath.string();
        idle.Loop = true;
        ctrlDef.EntryStateId = idle.Id;
        ctrlDef.States.push_back(idle);
        const auto ctrlPath = tempDir / "peek_ctrl.kiteasset";
        Check(AnimationAssetCodec::SaveAnimatorController(ctrlPath.string(), ctrlDef), "Save peek controller");

        RigGraphDefinition rgDef;
        rgDef.Id = "rg_m58_peek";
        rgDef.Name = "M58PeekRigGraph";
        rgDef.SkeletonRef = skelPath.string();
        rgDef.CompatibilitySignature = skelDef.CompatibilitySignature;
        const auto rgPath = tempDir / "peek_riggraph.kiteasset";
        Check(AnimationAssetCodec::SaveRigGraph(rgPath.string(), rgDef), "Save peek rig graph");

        // 1. Verify header peek matches full metadata for all 6 asset kinds
        AnimationAssetHeaderInfo hdr;
        Check(AnimationStudioPanel::PeekAnimationAssetHeader(skelPath, hdr) &&
              hdr.Kind == AssetKind::Skeleton && hdr.Name == "M58PeekRig" &&
              hdr.CompatibilitySignature == skelDef.CompatibilitySignature,
              "PeekAnimationAssetHeader Skeleton");
        Check(AnimationStudioPanel::PeekAnimationAssetHeader(meshPath, hdr) &&
              hdr.Kind == AssetKind::SkeletalMesh && hdr.SkeletonRef == skelPath.string(),
              "PeekAnimationAssetHeader SkeletalMesh");
        Check(AnimationStudioPanel::PeekAnimationAssetHeader(clipPath, hdr) &&
              hdr.Kind == AssetKind::AnimationClip && hdr.SkeletonRef == skelPath.string() &&
              hdr.CompatibilitySignature == skelDef.CompatibilitySignature,
              "PeekAnimationAssetHeader AnimationClip");
        Check(AnimationStudioPanel::PeekAnimationAssetHeader(mntPath, hdr) &&
              hdr.Kind == AssetKind::AnimationMontage && hdr.SkeletonRef == skelPath.string() &&
              hdr.CompatibilitySignature == skelDef.CompatibilitySignature,
              "PeekAnimationAssetHeader AnimationMontage (compatibilitySignature)");
        Check(AnimationStudioPanel::PeekAnimationAssetHeader(ctrlPath, hdr) &&
              hdr.Kind == AssetKind::AnimatorController && hdr.SkeletonRef == skelPath.string() &&
              hdr.CompatibilitySignature == skelDef.CompatibilitySignature,
              "PeekAnimationAssetHeader AnimatorController");
        Check(AnimationStudioPanel::PeekAnimationAssetHeader(rgPath, hdr) &&
              hdr.Kind == AssetKind::AnimationRigGraph && hdr.SkeletonRef == skelPath.string() &&
              hdr.CompatibilitySignature == skelDef.CompatibilitySignature,
              "PeekAnimationAssetHeader AnimationRigGraph");

        // 2. Verify opening Clip/Controller on same skeleton reuses loaded Skeleton pointer without reload
        AnimationStudioPanel panel;
        Check(panel.OpenAsset(skelPath), "Open peek skeleton");
        const Skeleton* initialSkelPtr = panel.GetSkeleton().get();
        Check(initialSkelPtr != nullptr, "Initial skeleton loaded");
        Check(panel.GetCompatibleClipPaths().size() == 1u, "Single-pass discovers exactly 1 clip (no dup)");
        Check(panel.GetCompatibleMontagePaths().size() == 1u, "Single-pass discovers exactly 1 montage (no dup)");
        Check(panel.GetCompatibleControllerPaths().size() == 1u, "Single-pass discovers exactly 1 controller (no dup)");
        Check(panel.GetCompatibleMeshPaths().size() == 1u, "Single-pass discovers exactly 1 mesh (no dup)");

        // 3. Mode switching without explicit docs does not create phantom docs or errors
        panel.SetMode(AnimationStudioMode::Clip);
        Check(!panel.HasExplicitClipDocument(), "SetMode(Clip) does not invent explicit Clip doc");
        panel.SetMode(AnimationStudioMode::Controller);
        Check(!panel.HasExplicitControllerDocument(), "SetMode(Controller) does not invent explicit Controller doc");
        panel.SetMode(AnimationStudioMode::Rig);

        // 4. Repeated cached PreviewClipInPlace stays in Rig mode without dirtying ClipDoc
        std::string previewErr;
        Check(panel.PreviewClipInPlace(clipPath, &previewErr), "First PreviewClipInPlace (cache fill)");
        Check(panel.PreviewClipInPlace(clipPath, &previewErr), "Second PreviewClipInPlace (cache hit)");
        Check(panel.GetMode() == AnimationStudioMode::Rig && !panel.HasExplicitClipDocument() && !panel.IsClipDirty(),
              "PreviewClipInPlace stays clean in Rig mode");
        panel.ClearInPlacePreview();

        // 5. Open clip & controller on same skeleton keeps exact same Skeleton instance pointer
        Check(panel.OpenAsset(clipPath), "Open peek clip");
        Check(panel.GetSkeleton().get() == initialSkelPtr, "Opening same-rig Clip skips Skeleton reload");
        Check(panel.OpenAsset(ctrlPath), "Open peek controller");
        Check(panel.GetSkeleton().get() == initialSkelPtr, "Opening same-rig Controller skips Skeleton reload");

        std::filesystem::remove_all(tempDir, ec);
    }

    void TestUE5StudioGizmoMathAndState() {
        PerspectiveCamera cam(45.0f, 16.0f / 9.0f, 0.1f, 100.0f);
        cam.SetViewMatrix(glm::lookAt(glm::vec3(0.0f, 1.0f, 4.0f), glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f)),
                          glm::vec3(0.0f, 1.0f, 4.0f));
        const ImVec2 imgMin(0.0f, 0.0f);
        const ImVec2 imgMax(1280.0f, 720.0f);
        glm::vec3 orig(0.0f), dirCenter(0.0f), dirLeft(0.0f), dirRight(0.0f);
        Check(ComputeStudioGizmoRay(cam, imgMin, imgMax, ImVec2(640.0f, 360.0f), orig, dirCenter),
              "ComputeStudioGizmoRay center succeeds");
        Check(std::abs(glm::length(dirCenter) - 1.0f) < 1e-4f && dirCenter.z < -0.99f,
              "Center ray is normalized -Z forward");
        Check(ComputeStudioGizmoRay(cam, imgMin, imgMax, ImVec2(320.0f, 360.0f), orig, dirLeft) &&
              ComputeStudioGizmoRay(cam, imgMin, imgMax, ImVec2(960.0f, 360.0f), orig, dirRight),
              "Off-center rays succeed");
        Check(std::abs(dirLeft.x + dirRight.x) < 1e-4f && std::abs(dirLeft.z - dirRight.z) < 1e-4f,
              "Left and right rays are symmetric");

        Check(std::abs(SnapStudioGizmoScalar(22.0f, 15.0f) - 15.0f) < 1e-4f, "Snap 22 deg -> 15");
        Check(std::abs(SnapStudioGizmoScalar(23.0f, 15.0f) - 30.0f) < 1e-4f, "Snap 23 deg -> 30");
        Check(std::abs(SnapStudioGizmoScalar(-23.0f, 15.0f) + 30.0f) < 1e-4f, "Snap -23 deg -> -30");
        Check(std::abs(SnapStudioGizmoScalar(0.074f, 0.05f) - 0.05f) < 1e-4f, "Snap 0.074m -> 0.05m");
        Check(std::abs(SnapStudioGizmoScalar(0.076f, 0.05f) - 0.10f) < 1e-4f, "Snap 0.076m -> 0.10m");
        Check(std::abs(SnapStudioGizmoScalar(1.24f, 0.1f) - 1.2f) < 1e-4f, "Snap scale 1.24 -> 1.2");
        Check(std::abs(SnapStudioGizmoScalar(1.26f, 0.1f) - 1.3f) < 1e-4f, "Snap scale 1.26 -> 1.3");
        StudioGizmoParams defaultGp;
        Check(glm::length(defaultGp.CurrentScale - glm::vec3(1.0f)) < 1e-5f, "StudioGizmoParams default CurrentScale is (1,1,1)");
        StudioGizmoState defaultGs;
        Check(glm::length(defaultGs.DragCurrentScaleFactor - glm::vec3(1.0f)) < 1e-5f, "StudioGizmoState default scale factor is (1,1,1)");

        AnimationStudioPanel panel;
        Check(panel.GetFKGizmoSpace() == StudioGizmoSpace::Local, "Default gizmo space is Local");
        panel.SetFKGizmoSpace(StudioGizmoSpace::World);
        Check(panel.GetFKGizmoSpace() == StudioGizmoSpace::World, "Gizmo space toggles to World");
        panel.SetFKSnapEnabled(true);
        panel.SetFKRotateSnapDegrees(500.0f);
        panel.SetFKTranslateSnapMeters(-1.0f);
        Check(panel.IsFKSnapEnabled(), "FK snap enables cleanly");
        Check(std::abs(panel.GetFKRotateSnapDegrees() - 90.0f) < 1e-4f, "Rotate snap clamped to 90");
        Check(std::abs(panel.GetFKTranslateSnapMeters() - 0.001f) < 1e-5f, "Translate snap clamped to 0.001");
    }

    void TestSkeletonTabErgonomicsAndHealth() {
        const std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "kite_m58_skel_ux_test";
        std::filesystem::create_directories(tempDir);

        auto buildRig = []() {
            auto rig = std::make_shared<Skeleton>("M58SkelUxRig");
            const int root = rig->AddBone(MakeBone("root", -1, { 0.0f, 0.0f, 0.0f }));
            const int pelvis = rig->AddBone(MakeBone("pelvis", root, { 0.0f, 1.0f, 0.0f }));
            const int spine = rig->AddBone(MakeBone("spine_01", pelvis, { 0.0f, 0.35f, 0.0f }));
            rig->AddBone(MakeBone("head", spine, { 0.0f, 0.45f, 0.0f }));
            const int uArmL = rig->AddBone(MakeBone("UpperArm_L", spine, { -0.2f, 0.25f, 0.0f }));
            const int lArmL = rig->AddBone(MakeBone("LowerArm_L", uArmL, { -0.25f, 0.0f, 0.0f }));
            const int handL = rig->AddBone(MakeBone("LeftHand", lArmL, { -0.25f, 0.0f, 0.0f }));
            rig->AddBone(MakeBone("middle_02_l", handL, { -0.08f, 0.0f, 0.0f }));
            const int uArmR = rig->AddBone(MakeBone("UpperArm_R", spine, { 0.2f, 0.25f, 0.0f }));
            const int lArmR = rig->AddBone(MakeBone("LowerArm_R", uArmR, { 0.25f, 0.0f, 0.0f }));
            const int handR = rig->AddBone(MakeBone("RightHand", lArmR, { 0.25f, 0.0f, 0.0f }));
            rig->AddBone(MakeBone("middle_02_r", handR, { 0.08f, 0.0f, 0.0f }));
            rig->AddBone(MakeBone("ik_foot_l", root, { -0.1f, 0.0f, 0.0f }));

            const size_t n = rig->GetBoneCount();
            std::vector<glm::mat4> globals(n, glm::mat4(1.0f));
            for (size_t i = 0; i < n; ++i) {
                const auto* b = rig->GetBone(static_cast<int>(i));
                globals[i] = (b->ParentID >= 0) ? (globals[static_cast<size_t>(b->ParentID)] * b->LocalTransform) : b->LocalTransform;
                if (auto* mut = rig->GetBone(static_cast<int>(i))) mut->InverseBindMatrix = glm::inverse(globals[i]);
            }
            rig->RebuildDerivedData();
            return rig;
        };

        auto rig = buildRig();
        SkeletonDefinition skelDef;
        skelDef.Id = "skel_m58_ux";
        skelDef.Name = "M58SkelUxRig";
        skelDef.CompatibilitySignature = SkeletonDefinition::ComputeSignature(rig->GetBones());
        skelDef.Bones = rig->GetBones();
        const auto skelPath = tempDir / "m58_skel_ux.kiteasset";
        Check(AnimationAssetCodec::SaveSkeleton(skelPath.string(), skelDef), "Save UX test skeleton");

        AnimationStudioPanel panel;
        Check(panel.OpenAsset(skelPath), "Open UX test skeleton");

        // 1. FocusBone / FocusSelectedBone
        panel.FocusPreviewBounds();
        const float fullZoom = panel.GetCameraZoom();
        Check(panel.FocusBone("middle_02_l"), "FocusBone(middle_02_l) succeeds");
        Check(panel.GetCameraZoom() < fullZoom, "FocusBone zooms closer for small finger bone");
        Check(panel.GetCameraZoom() < 0.5f, "FocusBone applies tight close-up zoom");
        Check(!panel.FocusBone("nonexistent_bone"), "FocusBone returns false for unknown bone");
        panel.SetSelectedBoneName("head");
        Check(panel.FocusSelectedBone(), "FocusSelectedBone succeeds");

        // 2. Opposite bone lookup (_l<->_r, _L<->_R, Left<->Right, center->empty)
        Check(panel.FindOppositeBoneName("middle_02_l") == "middle_02_r", "Opposite middle_02_l -> middle_02_r");
        Check(panel.FindOppositeBoneName("middle_02_r") == "middle_02_l", "Opposite middle_02_r -> middle_02_l");
        Check(panel.FindOppositeBoneName("UpperArm_L") == "UpperArm_R", "Opposite UpperArm_L -> UpperArm_R");
        Check(panel.FindOppositeBoneName("UpperArm_R") == "UpperArm_L", "Opposite UpperArm_R -> UpperArm_L");
        Check(panel.FindOppositeBoneName("LeftHand") == "RightHand", "Opposite LeftHand -> RightHand");
        Check(panel.FindOppositeBoneName("RightHand") == "LeftHand", "Opposite RightHand -> LeftHand");
        Check(panel.FindOppositeBoneName("pelvis").empty(), "Opposite pelvis is empty");
        panel.SetSelectedBoneName("UpperArm_L");
        Check(panel.SelectOppositeBone() && panel.GetSelectedBoneName() == "UpperArm_R", "SelectOppositeBone switches selection");

        // 3. Display toggles
        Check(!panel.GetShowBoneAxes(), "ShowBoneAxes defaults to false");
        Check(!panel.GetShowBoneNames(), "ShowBoneNames defaults to false");
        panel.SetShowBoneAxes(true);
        panel.SetShowBoneNames(true);
        Check(panel.GetShowBoneAxes() && panel.GetShowBoneNames(), "ShowBoneAxes/Names toggle on");

        // 4. Numeric Test Pose Rotation (degrees)
        auto getHandLPos = [&]() {
            const auto sk = panel.GetSkeleton();
            AnimationPose p(sk->GetBoneCount());
            if (!panel.GetPreviewPose(p) || p.Transforms.size() != sk->GetBoneCount()) {
                p.InitFromSkeletonBindPose(*sk);
            }
            std::vector<glm::mat4> g;
            p.ComputeGlobalMatrices(*sk, g);
            return glm::vec3(g[static_cast<size_t>(sk->FindBoneIndex("LeftHand"))][3]);
        };
        const glm::vec3 bindHandL = getHandLPos();
        panel.SetStudioFKBoneRotationEulerDeg("UpperArm_L", glm::vec3(0.0f, 0.0f, 90.0f));
        const glm::vec3 rotRead = panel.GetStudioFKBoneRotationEulerDeg("UpperArm_L");
        Check(glm::length(rotRead - glm::vec3(0.0f, 0.0f, 90.0f)) < 1e-3f,
              "GetStudioFKBoneRotationEulerDeg returns exact (0, 0, 90)");
        const glm::vec3 posedHandL = getHandLPos();
        Check(glm::length(posedHandL - bindHandL) > 0.2f,
              "Numeric 90 deg rotation moves child hand bone");

        // 5. Subtree Reset (Reset Bone & Children)
        panel.SetStudioFKBoneRotationEulerDeg("LowerArm_L", glm::vec3(0.0f, 45.0f, 0.0f));
        panel.SetStudioFKBoneRotationEulerDeg("UpperArm_R", glm::vec3(0.0f, 0.0f, -45.0f));
        Check(panel.HasStudioFKBoneOverridesInSubtree("UpperArm_L"), "HasStudioFKBoneOverridesInSubtree true for UpperArm_L");
        const size_t resetCount = panel.ResetStudioBoneAndChildrenOverrides("UpperArm_L");
        Check(resetCount == 2u, "ResetStudioBoneAndChildrenOverrides clears UpperArm_L + LowerArm_L");
        Check(!panel.HasStudioFKBoneOverridesInSubtree("UpperArm_L"), "Subtree cleared after reset");
        Check(glm::length(panel.GetStudioFKBoneRotationEulerDeg("UpperArm_L")) < 1e-4f, "UpperArm_L rotation reset to 0");
        Check(std::abs(panel.GetStudioFKBoneRotationEulerDeg("UpperArm_R").z + 45.0f) < 1e-3f, "Sibling UpperArm_R unaffected");
        panel.ResetAllStudioBoneOverrides();

        // 6. Rig Health Report (healthy vs anomalies)
        const RigHealthReport healthy = panel.ComputeRigHealthReport();
        Check(healthy.IsHealthy(), "Healthy rig reports zero warnings");
        Check(std::abs(healthy.CharacterHeightMeters - 1.80f) < 0.05f, "Healthy rig height ~1.80m");
        Check(healthy.NegativeScaleBoneCount == 0u, "Healthy rig has 0 negative scale bones");
        Check(healthy.DegenerateBindBoneCount == 0u, "Healthy rig has 0 degenerate bind bones");
        Check(healthy.TotalBoneCount == 13u && healthy.HelperOrUnweightedBoneCount == 1u,
              "Healthy rig counts ik_foot_l as helper/IK bone");

        auto badRig = buildRig();
        if (auto* bNeg = badRig->GetBone(badRig->FindBoneIndex("UpperArm_R"))) {
            bNeg->LocalTransform = bNeg->LocalTransform * glm::scale(glm::mat4(1.0f), glm::vec3(-1.0f, 1.0f, 1.0f));
        }
        if (auto* bHead = badRig->GetBone(badRig->FindBoneIndex("head"))) {
            bHead->LocalTransform = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 180.0f, 0.0f));
        }
        SkeletonDefinition badDef;
        badDef.Id = "skel_m58_bad";
        badDef.Name = "M58BadRig";
        badDef.CompatibilitySignature = SkeletonDefinition::ComputeSignature(badRig->GetBones());
        badDef.Bones = badRig->GetBones();
        const auto badPath = tempDir / "m58_skel_bad.kiteasset";
        Check(AnimationAssetCodec::SaveSkeleton(badPath.string(), badDef), "Save anomalous test skeleton");

        AnimationStudioPanel badPanel;
        Check(badPanel.OpenAsset(badPath), "Open anomalous test skeleton");
        const RigHealthReport badHealth = badPanel.ComputeRigHealthReport();
        Check(!badHealth.IsHealthy(), "Anomalous rig reports warnings");
        Check(badHealth.NegativeScaleBoneCount == 1u, "Detects 1 negative scale bone");
        Check(badHealth.CharacterHeightMeters > 100.0f, "Reports unscaled character height (>100m)");
        Check(badHealth.Warnings.size() >= 2u, "Reports both negative-scale and height warnings");

        std::error_code ec;
        std::filesystem::remove_all(tempDir, ec);
    }

    void TestAnimationsTabGroup1Upgrades() {
        const std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "kite_m58_anim_group1_test";
        std::filesystem::create_directories(tempDir);

        auto rig = BuildTestRig();
        SkeletonDefinition skelDef;
        skelDef.Id = "skel_m58_g1";
        skelDef.Name = "M58Group1Rig";
        skelDef.CompatibilitySignature = SkeletonDefinition::ComputeSignature(rig->GetBones());
        skelDef.Bones = rig->GetBones();
        const auto skelPath = tempDir / "m58_g1_rig.kiteasset";
        Check(AnimationAssetCodec::SaveSkeleton(skelPath.string(), skelDef), "Save G1 test skeleton");

        // Build an animated clip where Spine rotates 60 deg around X over 1.0s
        AnimationClipDefinition clipDef;
        clipDef.Id = "clip_m58_g1_swing";
        clipDef.Name = "SwingClip";
        clipDef.SkeletonRef = skelPath.string();
        clipDef.CompatibilitySignature = skelDef.CompatibilitySignature;
        clipDef.Duration = 1.0f;
        clipDef.FrameRate = 30.0f;
        AnimationChannel spineCh;
        spineCh.BoneName = "Spine";
        spineCh.Rotations.push_back({ 0.0f, glm::quat(1.0f, 0.0f, 0.0f, 0.0f) });
        spineCh.Rotations.push_back({ 1.0f, glm::angleAxis(glm::radians(60.0f), glm::vec3(1.0f, 0.0f, 0.0f)) });
        clipDef.Channels.push_back(spineCh);
        AnimationChannel headCh;
        headCh.BoneName = "Head";
        headCh.Positions.push_back({ 0.0f, glm::vec3(0.0f, 0.45f, 0.0f) });
        clipDef.Channels.push_back(headCh);
        const auto clipPath = tempDir / "m58_g1_swing.kiteasset";
        Check(AnimationAssetCodec::SaveAnimationClip(clipPath.string(), clipDef), "Save G1 animated clip");

        AnimationStudioPanel panel;
        Check(panel.OpenAsset(clipPath), "Open G1 clip");

        // 1. Dope Sheet CollapseAll / ExpandAll
        Check(panel.GetCollapsedDopeBoneCount() == 0u, "Dope Sheet starts expanded");
        panel.CollapseAllDopeBones();
        Check(panel.GetCollapsedDopeBoneCount() == 2u, "CollapseAllDopeBones collapses Spine + Head");
        panel.ExpandAllDopeBones();
        Check(panel.GetCollapsedDopeBoneCount() == 0u, "ExpandAllDopeBones clears collapsed set");

        // 2. Montage 3D Clip Preview + Transport Duration sync
        panel.NewMontageDocument("ComboMontage");
        panel.MontageDefinition().ClipRef = clipPath.string();
        panel.SetMode(AnimationStudioMode::Montage);
        Check(panel.UpdateMontagePreviewPose(0.5f), "UpdateMontagePreviewPose succeeds with valid ClipRef");
        Check(std::abs(panel.GetActiveTransportDuration() - 1.0f) < 1e-3f,
              "GetActiveTransportDuration syncs to Montage clip duration (1.0s)");
        panel.SetPreviewTimeSeconds(0.5f);
        AnimationPose posed;
        Check(panel.GetPreviewPose(posed) && posed.Transforms.size() == rig->GetBoneCount(),
              "Montage preview outputs valid posed transforms");
        const int spineIdx = rig->FindBoneIndex("Spine");
        const glm::quat spineRot = glm::normalize(posed.Transforms[static_cast<size_t>(spineIdx)].Rotation);
        Check(std::abs(spineRot.w) < 0.99f,
              "Montage preview rotates Spine away from identity bind pose at t=0.5s");

        // 3. Montage Section & Notify State full editing APIs
        MontageSectionDefinition secA;
        secA.Name = "Attack1";
        secA.StartTime = 0.0f;
        secA.EndTime = 0.4f;
        Check(panel.AddMontageSection(secA), "AddMontageSection(Attack1)");
        MontageSectionDefinition secB;
        secB.Name = "Attack2";
        secB.StartTime = 0.4f;
        secB.EndTime = 0.9f;
        Check(panel.AddMontageSection(secB), "AddMontageSection(Attack2)");

        MontageSectionDefinition editedA = panel.MontageDefinition().Sections[0];
        editedA.Name = "Slash1";
        editedA.NextSectionName = "Attack2";
        editedA.EndTime = 0.45f;
        Check(panel.UpdateMontageSection(0, editedA), "UpdateMontageSection renames and links NextSectionName");
        Check(panel.MontageDefinition().Sections[0].Name == "Slash1" &&
              panel.MontageDefinition().Sections[0].NextSectionName == "Attack2",
              "Updated Montage section fields persisted");

        MontageSectionDefinition badSec = editedA;
        badSec.Name.clear();
        Check(!panel.UpdateMontageSection(0, badSec), "UpdateMontageSection rejects empty name");

        AnimationNotifyStateDefinition ns;
        ns.NotifyName = "ActiveWindow_0";
        ns.StartTime = 0.1f;
        ns.EndTime = 0.35f;
        Check(panel.AddMontageNotifyState(ns), "AddMontageNotifyState");
        Check(panel.RenameMontageNotifyState(0, "SwordHitbox"), "RenameMontageNotifyState");
        Check(!panel.RenameMontageNotifyState(0, ""), "RenameMontageNotifyState rejects empty name");
        Check(panel.ResizeMontageNotifyState(0, 0.15f, 0.55f), "ResizeMontageNotifyState");
        Check(panel.MontageDefinition().NotifyStates[0].NotifyName == "SwordHitbox" &&
              std::abs(panel.MontageDefinition().NotifyStates[0].EndTime - 0.55f) < 1e-4f,
              "NotifyState rename and resize persisted");

        std::error_code ec;
        std::filesystem::remove_all(tempDir, ec);
    }

    void TestAnimationsTabGroup2Upgrades() {
        const std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "kite_m58_anim_group2_test";
        std::filesystem::create_directories(tempDir);

        auto rig = BuildTestRig();
        SkeletonDefinition skelDef;
        skelDef.Id = "skel_m58_g2";
        skelDef.Name = "M58Group2Rig";
        skelDef.CompatibilitySignature = SkeletonDefinition::ComputeSignature(rig->GetBones());
        skelDef.Bones = rig->GetBones();
        const auto skelPath = tempDir / "m58_g2_rig.kiteasset";
        Check(AnimationAssetCodec::SaveSkeleton(skelPath.string(), skelDef), "Save G2 test skeleton");

        AnimationClipDefinition clipDef;
        clipDef.Id = "clip_m58_g2";
        clipDef.Name = "G2Walk";
        clipDef.SkeletonRef = skelPath.string();
        clipDef.CompatibilitySignature = skelDef.CompatibilitySignature;
        clipDef.Duration = 1.0f;
        clipDef.FrameRate = 30.0f;
        AnimationChannel spineCh;
        spineCh.BoneName = "Spine";
        spineCh.Rotations.push_back({ 0.0f, glm::quat(1.0f, 0.0f, 0.0f, 0.0f) });
        spineCh.Rotations.push_back({ 1.0f, glm::angleAxis(glm::radians(80.0f), glm::vec3(1.0f, 0.0f, 0.0f)) });
        clipDef.Channels.push_back(spineCh);
        AnimationEventDefinition evOut; evOut.Id = "ev1"; evOut.Name = "EarlyOut"; evOut.Time = 0.1f;
        AnimationEventDefinition evIn;  evIn.Id = "ev2";  evIn.Name = "Footstep"; evIn.Time = 0.5f;
        AnimationEventDefinition evLate;evLate.Id = "ev3";evLate.Name = "LateOut";  evLate.Time = 0.9f;
        clipDef.Events = { evOut, evIn, evLate };
        SyncMarkerDefinition mkIn; mkIn.Id = "mk1"; mkIn.Name = "LeftFoot"; mkIn.Time = 0.55f;
        clipDef.SyncMarkers = { mkIn };
        const auto clipPath = tempDir / "m58_g2_walk.kiteasset";
        Check(AnimationAssetCodec::SaveAnimationClip(clipPath.string(), clipDef), "Save G2 clip");

        AnimationStudioPanel panel;
        Check(panel.OpenAsset(clipPath), "Open G2 clip");

        // 1. Root Motion config + Undo/Redo
        RootMotionConfig rm;
        rm.Mode = RootMotionMode::RootBone;
        rm.ExtractTranslationX = true;
        rm.ExtractTranslationZ = true;
        rm.ExtractYaw = true;
        Check(panel.SetClipRootMotionConfig(rm), "SetClipRootMotionConfig(RootBone)");
        Check(panel.ClipDocument().GetDefinition().RootMotion.Mode == RootMotionMode::RootBone &&
              panel.ClipDocument().GetDefinition().RootMotion.ExtractTranslationZ,
              "Root Motion config stored on clip");
        Check(panel.ClipDocument().Undo(), "Undo Root Motion edit");
        Check(panel.ClipDocument().GetDefinition().RootMotion.Mode == RootMotionMode::None,
              "Undo restores RootMotionMode::None");
        Check(panel.ClipDocument().Redo(), "Redo Root Motion edit");

        // 2. CollectCrossedClipFeedback (forward cross + loop wraparound)
        panel.ClearFiredClipFeedback();
        panel.CollectCrossedClipFeedback(0.45f, 0.60f, false);
        Check(panel.GetFiredClipFeedback().size() == 2u, "Fires Event + SyncMarker crossed in [0.45, 0.60]");
        panel.ClearFiredClipFeedback();
        panel.CollectCrossedClipFeedback(0.85f, 0.15f, true);
        Check(panel.GetFiredClipFeedback().size() == 2u, "Fires LateOut + EarlyOut across loop wraparound");

        // 3. TrimClipRange + Undo
        Check(panel.TrimClipRange(0.25f, 0.75f), "TrimClipRange(0.25, 0.75)");
        const auto& trimmed = panel.ClipDocument().GetDefinition();
        Check(std::abs(trimmed.Duration - 0.50f) < 1e-4f, "Trimmed duration is 0.50s");
        Check(trimmed.Events.size() == 1u && trimmed.Events[0].Name == "Footstep" &&
              std::abs(trimmed.Events[0].Time - 0.25f) < 1e-4f,
              "Trim keeps & shifts interior Event, drops exterior Events");
        Check(trimmed.SyncMarkers.size() == 1u &&
              std::abs(trimmed.SyncMarkers[0].Time - 0.30f) < 1e-4f,
              "Trim keeps & shifts interior SyncMarker");
        Check(!trimmed.Channels.empty() && trimmed.Channels[0].Rotations.size() == 2u &&
              std::abs(trimmed.Channels[0].Rotations[0].Value.w) < 0.995f,
              "Trim interpolates boundary rotation keys");
        Check(panel.ClipDocument().Undo(), "Undo TrimClipRange");
        Check(std::abs(panel.ClipDocument().GetDefinition().Duration - 1.0f) < 1e-4f,
              "Undo restores original 1.0s duration");

        // 4. Montage Undo / Redo
        panel.NewMontageDocument("UndoMontage");
        Check(!panel.CanUndoMontage() && !panel.CanRedoMontage(), "Fresh Montage undo/redo empty");
        MontageSectionDefinition sec;
        sec.Name = "Slash";
        sec.StartTime = 0.0f;
        sec.EndTime = 0.4f;
        Check(panel.AddMontageSection(sec), "AddMontageSection pushes undo");
        Check(panel.CanUndoMontage(), "CanUndoMontage true after AddMontageSection");
        AnimationNotifyStateDefinition ns;
        ns.NotifyName = "Active";
        ns.StartTime = 0.1f;
        ns.EndTime = 0.3f;
        Check(panel.AddMontageNotifyState(ns), "AddMontageNotifyState");
        Check(panel.RenameMontageNotifyState(0, "Hitbox"), "RenameMontageNotifyState");
        Check(panel.MontageDefinition().NotifyStates[0].NotifyName == "Hitbox", "NotifyState renamed to Hitbox");
        Check(panel.UndoMontage(), "UndoMontage reverts rename");
        Check(panel.MontageDefinition().NotifyStates[0].NotifyName == "Active", "Undo restored NotifyState name");
        Check(panel.RedoMontage(), "RedoMontage reapplies rename");
        Check(panel.MontageDefinition().NotifyStates[0].NotifyName == "Hitbox", "Redo restored Hitbox name");

        // 5. Character Asset Shelf Rename & Delete
        const auto mntPath = tempDir / "m58_g2_mnt.kiteasset";
        Check(panel.SaveMontageDocumentAs(mntPath), "Save Montage for rename/delete test");
        Check(std::filesystem::exists(mntPath), "Saved Montage exists on disk");
        Check(panel.RenameCompatibleAsset(mntPath, "m58_g2_mnt_renamed"), "RenameCompatibleAsset succeeds");
        const auto renamedPath = tempDir / "m58_g2_mnt_renamed.kiteasset";
        Check(!std::filesystem::exists(mntPath) && std::filesystem::exists(renamedPath),
              "Old file moved to renamed file on disk");
        Check(!panel.RenameCompatibleAsset(renamedPath, "bad/name"), "Rename rejects invalid filename characters");
        Check(!panel.DeleteCompatibleAsset(skelPath), "Delete refuses to delete active Skeleton");
        Check(panel.DeleteCompatibleAsset(renamedPath), "DeleteCompatibleAsset removes Montage");
        Check(!std::filesystem::exists(renamedPath), "Deleted Montage removed from disk");
        Check(!panel.HasExplicitMontageDocument(), "Deleting active Montage closes active Montage doc");

        std::error_code ec;
        std::filesystem::remove_all(tempDir, ec);
    }

    void TestAnimatorTabGroup0Fixes() {
        const std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "kite_m58_animator_g0_test";
        std::filesystem::create_directories(tempDir);

        auto rig = BuildTestRig();
        SkeletonDefinition skelDef;
        skelDef.Id = "skel_m58_ag0";
        skelDef.Name = "M58AnimatorG0Rig";
        skelDef.CompatibilitySignature = SkeletonDefinition::ComputeSignature(rig->GetBones());
        skelDef.Bones = rig->GetBones();
        const auto skelPath = tempDir / "m58_ag0_rig.kiteasset";
        Check(AnimationAssetCodec::SaveSkeleton(skelPath.string(), skelDef), "Save AG0 test skeleton");

        auto saveSimpleClip = [&](const char* id, const char* name, const char* filename) {
            AnimationClipDefinition cd;
            cd.Id = id;
            cd.Name = name;
            cd.SkeletonRef = skelPath.string();
            cd.CompatibilitySignature = skelDef.CompatibilitySignature;
            cd.Duration = 1.0f;
            cd.FrameRate = 30.0f;
            AnimationChannel ch;
            ch.BoneName = "Spine";
            ch.Rotations.push_back({ 0.0f, glm::quat(1.0f, 0.0f, 0.0f, 0.0f) });
            ch.Rotations.push_back({ 1.0f, glm::angleAxis(glm::radians(25.0f), glm::vec3(1.0f, 0.0f, 0.0f)) });
            cd.Channels.push_back(ch);
            const auto p = tempDir / filename;
            Check(AnimationAssetCodec::SaveAnimationClip(p.string(), cd), (std::string("Save AG0 clip ") + name).c_str());
            return p;
        };

        saveSimpleClip("clip_ag0_idle", "idle_test", "idle_test.kiteasset");
        saveSimpleClip("clip_ag0_walk", "walk_test", "walk_test.kiteasset");
        saveSimpleClip("clip_ag0_run",  "run_test",  "run_test.kiteasset");

        AnimationStudioPanel panel;
        Check(panel.OpenAsset(skelPath), "Open AG0 skeleton");
        Check(panel.NewLocomotionStarterController("StarterLoco"), "NewLocomotionStarterController succeeds");
        Check(panel.IsPlaying(), "NewLocomotionStarterController enables playback automatically");
        Check(panel.GetControllerCompileErrors().empty(), "Starter controller compiles cleanly");

        const auto& ctrlDef = panel.ControllerDocument().GetDefinition();
        Check(ctrlDef.Transitions.size() == 4u, "Starter controller creates 4 transitions");
        for (const auto& tr : ctrlDef.Transitions) {
            Check(!tr.ConditionGroups.empty() && tr.AllConditions.empty(),
                  "Starter transition uses ConditionGroups instead of legacy AllConditions");
        }

        // PoseVM node CRUD + Reorder + Undo/Redo
        Check(panel.AddControllerPoseGraphNode("EvaluateSlot", "UpperSlot", "DefaultSlot"), "Add PoseVM EvaluateSlot");
        Check(panel.AddControllerPoseGraphNode("ApplyFootIK", "FootIK", ""), "Add PoseVM ApplyFootIK");
        Check(panel.ControllerDocument().GetDefinition().PoseGraphNodes.size() == 2u, "Two PoseVM nodes present");

        PoseGraphNodeDefinition editedSlot = panel.ControllerDocument().GetDefinition().PoseGraphNodes[0];
        editedSlot.TargetRef = "UpperBodySlot";
        Check(panel.UpdateControllerPoseGraphNode(0, editedSlot), "Update PoseVM node TargetRef");
        Check(panel.ControllerDocument().GetDefinition().PoseGraphNodes[0].TargetRef == "UpperBodySlot",
              "PoseVM TargetRef updated to UpperBodySlot");

        Check(panel.ReorderControllerPoseGraphNodes(0, 1), "Reorder PoseVM nodes (0 -> 1)");
        Check(panel.ControllerDocument().GetDefinition().PoseGraphNodes[1].NodeType == "EvaluateSlot",
              "EvaluateSlot moved to index 1");

        Check(panel.RemoveControllerPoseGraphNode(0), "Remove PoseVM node at index 0");
        Check(panel.ControllerDocument().GetDefinition().PoseGraphNodes.size() == 1u,
              "One PoseVM node remaining after remove");
        Check(panel.ControllerDocument().Undo(), "Undo Remove PoseVM node");
        Check(panel.ControllerDocument().GetDefinition().PoseGraphNodes.size() == 2u,
              "Undo restores removed PoseVM node");

        // Save, reopen controller -> auto-play + live parameter reset
        const auto ctrlPath = tempDir / "m58_ag0_ctrl.kiteasset";
        Check(panel.SaveControllerDocumentAs(ctrlPath), "Save AG0 controller");
        panel.SetPlaying(false);
        Check(!panel.IsPlaying(), "Playback paused before reopen");
        Check(panel.OpenAsset(ctrlPath), "Reopen saved AG0 controller");
        Check(panel.IsPlaying(), "Opening AnimatorController auto-enables playback");

        panel.SetPreviewControllerParameterFloat("Speed", 4.5f);
        Check(panel.GetPreviewControllerAnimator() != nullptr &&
              std::abs(panel.GetPreviewControllerAnimator()->GetFloat("Speed", 0.0f) - 4.5f) < 1e-3f,
              "Preview Speed parameter updated to 4.5");
        panel.ResetControllerPreviewParametersToDefaults();
        Check(panel.GetPreviewControllerAnimator() != nullptr &&
              std::abs(panel.GetPreviewControllerAnimator()->GetFloat("Speed", 99.0f) - 0.0f) < 1e-3f,
              "ResetControllerPreviewParametersToDefaults restores Speed to 0.0");

        std::error_code ec;
        std::filesystem::remove_all(tempDir, ec);
    }

    void TestAnimatorTabGroup1Upgrades() {
        const std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "kite_m58_animator_g1_test";
        std::filesystem::create_directories(tempDir);

        auto rig = BuildTestRig();
        SkeletonDefinition skelDef;
        skelDef.Id = "skel_m58_ag1";
        skelDef.Name = "M58AnimatorG1Rig";
        skelDef.CompatibilitySignature = SkeletonDefinition::ComputeSignature(rig->GetBones());
        skelDef.Bones = rig->GetBones();
        const auto skelPath = tempDir / "m58_ag1_rig.kiteasset";
        Check(AnimationAssetCodec::SaveSkeleton(skelPath.string(), skelDef), "Save AG1 test skeleton");

        AnimationClipDefinition clipDef;
        clipDef.Id = "clip_ag1_walk";
        clipDef.Name = "AG1Walk";
        clipDef.SkeletonRef = skelPath.string();
        clipDef.CompatibilitySignature = skelDef.CompatibilitySignature;
        clipDef.Duration = 1.0f;
        clipDef.FrameRate = 30.0f;
        AnimationChannel ch;
        ch.BoneName = "Spine";
        ch.Rotations.push_back({ 0.0f, glm::quat(1.0f, 0.0f, 0.0f, 0.0f) });
        ch.Rotations.push_back({ 1.0f, glm::angleAxis(glm::radians(20.0f), glm::vec3(1.0f, 0.0f, 0.0f)) });
        clipDef.Channels.push_back(ch);
        const auto clipPath = tempDir / "m58_ag1_walk.kiteasset";
        Check(AnimationAssetCodec::SaveAnimationClip(clipPath.string(), clipDef), "Save AG1 clip");

        AnimationStudioPanel panel;
        Check(panel.OpenAsset(skelPath), "Open AG1 skeleton");
        panel.NewControllerDocument("G1Controller");

        // 1. Canvas model exposes wire-drop menu & all 4 node types
        const NodeCanvasModel canvasModel = panel.BuildControllerCanvasModel();
        Check(canvasModel.OpenCreateMenuOnWireDrop, "Canvas OpenCreateMenuOnWireDrop is enabled");
        size_t stateCatalogCount = 0;
        bool hasMM = false;
        for (const auto& entry : canvasModel.Catalog) {
            if (entry.Category == "States") ++stateCatalogCount;
            if (entry.TypeID == "MotionMatching") hasMM = true;
        }
        Check(stateCatalogCount == 4u, "Canvas catalog contains 4 state node types");
        Check(hasMM, "Canvas catalog includes MotionMatching");

        // 2. SyncGroup & SyncRole persistence on State and BlendPoints
        ParameterDefinition pSpd;
        pSpd.Id = "p_spd";
        pSpd.Name = "Speed";
        pSpd.Type = AnimatorParameterType::Float;
        pSpd.Default = 0.0f;
        Check(panel.AddControllerParameter(pSpd), "Add Speed param");

        StateDefinition bs;
        bs.Id = "st_bs";
        bs.Name = "Loco1D";
        bs.NodeType = AnimationNodeType::BlendSpace1D;
        bs.BlendParameterX = "Speed";
        bs.SyncGroupName = "LocomotionFeet";
        bs.SyncRole = SyncGroupRole::Leader;
        BlendClipDefinition bp0;
        bp0.Id = "bp_0";
        bp0.Value = 0.0f;
        bp0.ClipRef = clipPath.string();
        bp0.SyncRole = SyncGroupRole::Leader;
        BlendClipDefinition bp1;
        bp1.Id = "bp_1";
        bp1.Value = 3.0f;
        bp1.ClipRef = clipPath.string();
        bp1.SyncRole = SyncGroupRole::Follower;
        bs.BlendPoints = { bp0, bp1 };
        Check(panel.AddControllerState(bs), "Add BlendSpace1D state with SyncGroup");
        const auto* stRead = panel.ControllerDocument().GetDefinition().FindState("st_bs");
        Check(stRead != nullptr && stRead->SyncGroupName == "LocomotionFeet" &&
              stRead->SyncRole == SyncGroupRole::Leader &&
              stRead->BlendPoints.size() == 2u &&
              stRead->BlendPoints[1].SyncRole == SyncGroupRole::Follower,
              "SyncGroupName and SyncRole persisted on State and BlendPoints");

        // 3. Hierarchical Avatar Mask branch tools + Undo
        AvatarMaskDefinition mask;
        mask.Id = "mask_upper";
        mask.Name = "UpperBody";
        mask.DefaultIncluded = false;
        Check(panel.AddControllerMask(mask), "Add UpperBody mask");
        Check(panel.SetControllerMaskBranchWeight("mask_upper", "Spine", 1.0f), "Include Spine branch");

        auto weightOf = [&](const char* boneName) -> float {
            const auto* m = panel.ControllerDocument().GetDefinition().FindMask("mask_upper");
            if (!m) return -1.0f;
            for (const auto& bw : m->BoneWeights) {
                if (bw.BoneName == boneName) return bw.Weight;
            }
            return m->DefaultIncluded ? 1.0f : 0.0f;
        };
        Check(weightOf("Spine") > 0.5f && weightOf("Head") > 0.5f && weightOf("Hips") < 0.5f,
              "Branch include sets Spine + Head to 1.0 and leaves Hips at 0.0");

        Check(panel.InvertControllerMaskWeights("mask_upper"), "Invert mask weights");
        Check(weightOf("Spine") < 0.5f && weightOf("Head") < 0.5f && weightOf("Hips") > 0.5f,
              "Invert flips Spine/Head to 0.0 and Hips to 1.0");

        Check(panel.SetControllerMaskAllWeights("mask_upper", 1.0f), "Set all mask weights to 1.0");
        Check(weightOf("Spine") > 0.5f && weightOf("Hips") > 0.5f, "All mask weights are 1.0");

        Check(panel.ControllerDocument().Undo(), "Undo SetControllerMaskAllWeights");
        Check(weightOf("Spine") < 0.5f && weightOf("Hips") > 0.5f, "Undo restores inverted weights");

        std::error_code ec;
        std::filesystem::remove_all(tempDir, ec);
    }

    void TestAnimatorTabGroup2MotionMatching() {
        const std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "kite_m58_animator_g2_mm_test";
        std::filesystem::create_directories(tempDir);

        auto rig = std::make_shared<Skeleton>();
        Bone hips; hips.ID = 0; hips.ParentID = -1; hips.Name = "Hips";
        hips.LocalTransform = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 1.0f, 0.0f));
        rig->AddBone(hips);
        Bone spine; spine.ID = 1; spine.ParentID = 0; spine.Name = "Spine";
        spine.LocalTransform = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.4f, 0.0f));
        rig->AddBone(spine);
        Bone head; head.ID = 2; head.ParentID = 1; head.Name = "Head";
        head.LocalTransform = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.35f, 0.0f));
        rig->AddBone(head);
        Bone lFoot; lFoot.ID = 3; lFoot.ParentID = 0; lFoot.Name = "LeftFoot";
        lFoot.LocalTransform = glm::translate(glm::mat4(1.0f), glm::vec3(-0.12f, -1.0f, 0.0f));
        rig->AddBone(lFoot);
        Bone rFoot; rFoot.ID = 4; rFoot.ParentID = 0; rFoot.Name = "RightFoot";
        rFoot.LocalTransform = glm::translate(glm::mat4(1.0f), glm::vec3(0.12f, -1.0f, 0.0f));
        rig->AddBone(rFoot);

        SkeletonDefinition skelDef;
        skelDef.Id = "skel_m58_mm";
        skelDef.Name = "M58MMRig";
        skelDef.CompatibilitySignature = SkeletonDefinition::ComputeSignature(rig->GetBones());
        skelDef.Bones = rig->GetBones();
        const auto skelPath = tempDir / "m58_mm_rig.kiteasset";
        Check(AnimationAssetCodec::SaveSkeleton(skelPath.string(), skelDef), "Save MM test skeleton");

        auto saveMoveClip = [&](const char* id, const char* name, float speedZ, const char* filename) {
            AnimationClipDefinition cd;
            cd.Id = id;
            cd.Name = name;
            cd.SkeletonRef = skelPath.string();
            cd.CompatibilitySignature = skelDef.CompatibilitySignature;
            cd.Duration = 1.0f;
            cd.FrameRate = 30.0f;
            AnimationChannel hCh;
            hCh.BoneName = "Hips";
            hCh.Positions.push_back({ 0.0f, glm::vec3(0.0f, 1.0f, 0.0f) });
            hCh.Positions.push_back({ 1.0f, glm::vec3(0.0f, 1.0f, speedZ) });
            cd.Channels.push_back(hCh);
            AnimationChannel lfCh;
            lfCh.BoneName = "LeftFoot";
            lfCh.Positions.push_back({ 0.0f, glm::vec3(-0.12f, -1.0f, 0.0f) });
            lfCh.Positions.push_back({ 0.5f, glm::vec3(-0.12f, -0.85f, speedZ * 0.5f) });
            lfCh.Positions.push_back({ 1.0f, glm::vec3(-0.12f, -1.0f, speedZ) });
            cd.Channels.push_back(lfCh);
            AnimationChannel rfCh;
            rfCh.BoneName = "RightFoot";
            rfCh.Positions.push_back({ 0.0f, glm::vec3(0.12f, -1.0f, 0.0f) });
            rfCh.Positions.push_back({ 0.5f, glm::vec3(0.12f, -1.0f, speedZ * 0.5f) });
            rfCh.Positions.push_back({ 1.0f, glm::vec3(0.12f, -0.85f, speedZ) });
            cd.Channels.push_back(rfCh);
            const auto p = tempDir / filename;
            Check(AnimationAssetCodec::SaveAnimationClip(p.string(), cd), (std::string("Save MM clip ") + name).c_str());
            return p;
        };

        const auto walkPath = saveMoveClip("clip_mm_walk", "WalkFwd", 1.5f, "WalkFwd.kiteasset");
        const auto runPath  = saveMoveClip("clip_mm_run",  "RunFwd",  4.0f, "RunFwd.kiteasset");

        AnimationStudioPanel panel;
        Check(panel.OpenAsset(skelPath), "Open MM skeleton");

        PoseSearchDatabaseDefinition dbDef;
        dbDef.Name = "TestPoseDB";
        dbDef.PelvisBoneName = "Hips";
        dbDef.LeftFootBoneName = "LeftFoot";
        dbDef.RightFootBoneName = "RightFoot";
        dbDef.SampleRate = 30.0f;
        dbDef.ClipRefs = { walkPath.string(), runPath.string() };
        const auto dbPath = tempDir / "TestPoseDB.kiteasset";
        std::string buildErr;
        Check(panel.BuildAndSavePoseSearchDatabase(dbDef, dbPath, &buildErr), "BuildAndSavePoseSearchDatabase succeeds");
        Check(std::filesystem::exists(dbPath), "Saved PoseSearchDatabase file exists");

        bool foundDb = false;
        for (const auto& p : panel.GetCompatiblePoseDatabasePaths()) {
            if (p.filename() == "TestPoseDB.kiteasset") foundDb = true;
        }
        Check(foundDb, "Compatible PoseDatabase list refreshed after save");

        panel.NewControllerDocument("MMController");
        StateDefinition mmState;
        mmState.Id = "st_mm";
        mmState.Name = "LocomotionMM";
        mmState.NodeType = AnimationNodeType::MotionMatching;
        mmState.MotionAssetRef = dbPath.string();
        mmState.Loop = true;
        Check(panel.AddControllerState(mmState), "Add MotionMatching state");
        Check(panel.SetControllerEntryState("st_mm"), "Set MotionMatching state as entry");
        Check(panel.GetControllerCompileErrors().empty(), "MotionMatching controller compiles cleanly");
        const auto prog = panel.GetLastValidControllerProgram();
        Check(prog != nullptr && !prog->States.empty() && prog->States[0].PoseDatabase != nullptr,
              "Compiled program resolves PoseSearchDatabase on state 0");
        Check(prog && prog->States[0].PoseDatabase->GetEntryCount() > 0u,
              "Compiled PoseSearchDatabase contains pose entries");

        panel.SetPreviewMotionMatchDirection(30.0f, 2.5f);
        panel.StepControllerPreview(0.05f);
        Check(panel.GetControllerCompileErrors().empty(), "MotionMatching preview step runs cleanly");

        std::error_code ec;
        std::filesystem::remove_all(tempDir, ec);
    }

    void TestAnimatorFSMReadabilityAndSoloPreview() {
        const std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "kite_m58_fsm_readability_test";
        std::filesystem::create_directories(tempDir);

        auto rig = BuildTestRig();
        SkeletonDefinition skelDef;
        skelDef.Id = "skel_m58_fsmr";
        skelDef.Name = "M58FSMReadRig";
        skelDef.CompatibilitySignature = SkeletonDefinition::ComputeSignature(rig->GetBones());
        skelDef.Bones = rig->GetBones();
        const auto skelPath = tempDir / "m58_fsmr_rig.kiteasset";
        Check(AnimationAssetCodec::SaveSkeleton(skelPath.string(), skelDef), "Save FSMR skeleton");

        AnimationClipDefinition clipDef;
        clipDef.Id = "clip_fsmr";
        clipDef.Name = "FSMRClip";
        clipDef.SkeletonRef = skelPath.string();
        clipDef.CompatibilitySignature = skelDef.CompatibilitySignature;
        clipDef.Duration = 1.0f;
        clipDef.FrameRate = 30.0f;
        AnimationChannel ch;
        ch.BoneName = "Spine";
        ch.Rotations.push_back({ 0.0f, glm::quat(1.0f, 0.0f, 0.0f, 0.0f) });
        ch.Rotations.push_back({ 1.0f, glm::angleAxis(glm::radians(30.0f), glm::vec3(1.0f, 0.0f, 0.0f)) });
        clipDef.Channels.push_back(ch);
        const auto clipPath = tempDir / "m58_fsmr_clip.kiteasset";
        Check(AnimationAssetCodec::SaveAnimationClip(clipPath.string(), clipDef), "Save FSMR clip");

        AnimationStudioPanel panel;
        Check(panel.OpenAsset(skelPath), "Open FSMR skeleton");
        panel.NewControllerDocument("FSMRController");

        ParameterDefinition pSpd; pSpd.Id = "p_spd"; pSpd.Name = "Speed"; pSpd.Type = AnimatorParameterType::Float; pSpd.Default = 0.0f;
        ParameterDefinition pGrd; pGrd.Id = "p_grd"; pGrd.Name = "IsGrounded"; pGrd.Type = AnimatorParameterType::Bool; pGrd.Default = true;
        ParameterDefinition pCrc; pCrc.Id = "p_crc"; pCrc.Name = "IsCrouching"; pCrc.Type = AnimatorParameterType::Bool; pCrc.Default = false;
        Check(panel.AddControllerParameter(pSpd), "Add Speed param");
        Check(panel.AddControllerParameter(pGrd), "Add IsGrounded param");
        Check(panel.AddControllerParameter(pCrc), "Add IsCrouching param");

        StateDefinition stIdle; stIdle.Id = "st_idle"; stIdle.Name = "Idle"; stIdle.NodeType = AnimationNodeType::Clip; stIdle.MotionAssetRef = clipPath.string(); stIdle.GraphPosition = { 0.0f, 0.0f };
        StateDefinition stLoco; stLoco.Id = "st_bs2d"; stLoco.Name = "Locomotion2D"; stLoco.NodeType = AnimationNodeType::BlendSpace2D; stLoco.BlendParameterX = "Speed"; stLoco.BlendParameterY = "Speed"; stLoco.GraphPosition = { 0.0f, 0.0f };
        BlendClipDefinition bp; bp.Id = "bp_0"; bp.Position = { 0.0f, 1.0f }; bp.ClipRef = clipPath.string();
        stLoco.BlendPoints = { bp };
        StateDefinition stJump; stJump.Id = "st_jump"; stJump.Name = "Jump"; stJump.NodeType = AnimationNodeType::Clip; stJump.MotionAssetRef = clipPath.string(); stJump.GraphPosition = { 0.0f, 0.0f };

        Check(panel.AddControllerState(stIdle), "Add Idle state");
        Check(panel.AddControllerState(stLoco), "Add Locomotion2D state");
        Check(panel.AddControllerState(stJump), "Add Jump state");
        Check(panel.SetControllerEntryState("st_idle"), "Set Idle entry state");

        TransitionDefinition tr1;
        tr1.Id = "tr_idle_loco";
        tr1.FromState = "st_idle";
        tr1.ToState = "st_bs2d";
        tr1.BlendMode = TransitionBlendMode::Inertialize;
        tr1.CrossfadeSeconds = 0.16f;
        ConditionGroupDefinition g1;
        g1.Conditions.push_back({ "p_spd", ConditionOperator::Greater, 0.15f });
        g1.Conditions.push_back({ "p_grd", ConditionOperator::IsTrue, true });
        tr1.ConditionGroups.push_back(g1);
        ConditionGroupDefinition g2;
        g2.Conditions.push_back({ "p_crc", ConditionOperator::IsTrue, true });
        tr1.ConditionGroups.push_back(g2);
        Check(panel.AddControllerTransition(tr1), "Add Idle -> Locomotion2D transition");

        TransitionDefinition tr2;
        tr2.Id = "tr_loco_jump";
        tr2.FromState = "st_bs2d";
        tr2.ToState = "st_jump";
        tr2.HasExitTime = true;
        tr2.ExitPhase = 0.85f;
        ConditionGroupDefinition g3;
        g3.Conditions.push_back({ "p_grd", ConditionOperator::IsFalse, false });
        tr2.ConditionGroups.push_back(g3);
        Check(panel.AddControllerTransition(tr2), "Add Locomotion2D -> Jump transition");

        // 1. Condition summary & tooltip formatting + canvas model routing flags
        const auto& def = panel.ControllerDocument().GetDefinition();
        const std::string s1 = AnimationStudioPanel::FormatTransitionConditionSummary(def, tr1);
        Check(s1.find("Speed > 0.15") != std::string::npos &&
              s1.find("IsGrounded") != std::string::npos &&
              s1.find(" & ") != std::string::npos &&
              s1.find(" | ") != std::string::npos &&
              s1.find("IsCrouching") != std::string::npos,
              "Condition summary formats OR-of-AND cleanly");
        const std::string s2 = AnimationStudioPanel::FormatTransitionConditionSummary(def, tr2);
        Check(s2.find("!IsGrounded") != std::string::npos && s2.find("Exit 85%") != std::string::npos,
              "Condition summary formats negated bool and Exit %");
        const std::string tip1 = AnimationStudioPanel::FormatTransitionTooltip(def, tr1);
        Check(tip1.find("Idle -> Locomotion2D") != std::string::npos &&
              tip1.find("Inertial 0.16s") != std::string::npos,
              "Transition tooltip contains header and blend mode");

        const NodeCanvasModel canvas = panel.BuildControllerCanvasModel();
        Check(canvas.StateMachineEdgeRouting, "Controller canvas enables StateMachineEdgeRouting");
        Check(canvas.FocusDimUnrelatedWires, "Controller canvas enables FocusDimUnrelatedWires");
        Check(canvas.Wires.size() == 2u && !canvas.Wires[0].Tooltip.empty() &&
              canvas.Wires[0].Label.find("Speed > 0.15") != std::string::npos,
              "Controller canvas wires carry condition labels and tooltips");

        // 2. Solo State Preview
        panel.SetPreviewControllerParameterFloat("Speed", 0.0f);
        panel.StepControllerPreview(0.05f);
        Check(panel.GetControllerTelemetry().ActiveStateName == "Idle", "Preview starts in Idle at Speed=0");
        Check(panel.SetSoloPreviewState("st_bs2d"), "SetSoloPreviewState(st_bs2d)");
        panel.StepControllerPreview(0.1f);
        Check(panel.GetSoloPreviewStateId() == "st_bs2d", "Solo preview ID tracks st_bs2d");
        Check(panel.GetControllerTelemetry().ActiveStateName == "Locomotion2D",
              "Solo preview stays locked in Locomotion2D even when Speed=0");
        panel.ClearSoloPreviewState();
        panel.StepControllerPreview(0.05f);
        Check(panel.GetSoloPreviewStateId().empty(), "ClearSoloPreviewState clears solo ID");
        Check(panel.GetControllerTelemetry().ActiveStateName == "Idle",
              "Clearing solo preview restores normal Idle entry state");

        // 3. Auto Layout + Undo
        Check(panel.AutoLayoutControllerStates(), "AutoLayoutControllerStates succeeds");
        const auto* laidIdle = panel.ControllerDocument().GetDefinition().FindState("st_idle");
        const auto* laidLoco = panel.ControllerDocument().GetDefinition().FindState("st_bs2d");
        const auto* laidJump = panel.ControllerDocument().GetDefinition().FindState("st_jump");
        Check(laidIdle && laidLoco && laidJump &&
              laidLoco->GraphPosition.x > laidIdle->GraphPosition.x + 150.0f &&
              laidJump->GraphPosition.x > laidLoco->GraphPosition.x + 150.0f,
              "AutoLayout arranges Idle -> Locomotion2D -> Jump into distinct columns");
        Check(panel.ControllerDocument().Undo(), "Undo AutoLayoutControllerStates");
        const auto* revertedLoco = panel.ControllerDocument().GetDefinition().FindState("st_bs2d");
        Check(revertedLoco && std::abs(revertedLoco->GraphPosition.x) < 1e-3f,
              "Undo restores original node position");

        std::error_code ec;
        std::filesystem::remove_all(tempDir, ec);
    }

    void TestLyraMannySimplifiedController() {
        const std::filesystem::path contentDir = std::filesystem::absolute("Samples/LyraAniGym/Content");
        const std::filesystem::path ctrlPath = contentDir / "characters/Lyra_Manny/Lyra_Manny_Controller.kiteasset";
        if (!std::filesystem::exists(ctrlPath)) {
            std::cout << "[M58] SKIP TestLyraMannySimplifiedController (sample asset missing)\n";
            return;
        }

        const std::filesystem::path prevAssetDir = FileSystem::GetAssetDirectory();
        FileSystem::SetAssetDirectory(contentDir);

        AnimationStudioPanel panel;
        std::string openErr;
        Check(panel.OpenAsset(ctrlPath, &openErr), "Open simplified Lyra_Manny_Controller.kiteasset");
        const auto& compileErrs = panel.GetControllerCompileErrors();
        if (!compileErrs.empty()) {
            std::cerr << "  Compile error: " << compileErrs.front() << "\n";
        }
        Check(compileErrs.empty(), "Simplified Lyra controller compiles with zero errors");

        const auto& def = panel.ControllerDocument().GetDefinition();
        Check(def.States.size() == 27u, "Hierarchical Lyra controller has 27 states");
        Check(def.SubStateMachines.size() == 7u, "Hierarchical Lyra controller has 7 SubStateMachines");
        Check(def.Conduits.size() == 4u, "Hierarchical Lyra controller has 4 Conduits");
        Check(def.Transitions.size() == 70u, "Hierarchical Lyra controller has 70 transitions");
        Check(def.Masks.size() == 2u, "Hierarchical Lyra controller has 2 AvatarMasks (NoRoot, UpperBody)");
        Check(def.Layers.size() == 2u, "Hierarchical Lyra controller has 2 Layers (AimOffset, JumpRecoveryAdditive)");
        Check(def.Actions.size() == 1u, "Hierarchical Lyra controller has 1 Action (JumpRecovery)");
        Check(def.PoseGraphNodes.size() == 6u && def.PoseGraphLinks.size() == 5u,
              "Hierarchical Lyra controller has 6 PoseGraphNodes and 5 PoseGraphLinks");
        Check(def.LayerInterfaces.size() == 1u,
              "Hierarchical Lyra controller has 1 LayerInterface (ILyraWeaponLayer)");

        // Verify clean hierarchical canvas models (no unused AnyState or (Up) Root inside Locomotion/Standing/Crouching)
        const NodeCanvasModel rootCanvas = panel.BuildControllerCanvasModel();
        Check(rootCanvas.Nodes.size() == 2u && rootCanvas.Wires.size() == 3u,
              "Lyra controller Root canvas shows Locomotion <-> InAir (2 nodes, 3 projected wires)");
        Check(panel.EnterSubStateMachine("sub-lyra-locomotion"), "Enter Locomotion Sub-FSM");
        const NodeCanvasModel locoCanvas = panel.BuildControllerCanvasModel();
        Check(locoCanvas.Nodes.size() == 5u,
              "Lyra controller Locomotion canvas shows Standing, CrouchEntry, Crouching, CrouchExit + external entry portal (5 nodes)");
        Check(panel.EnterSubStateMachine("sub-lyra-crouching"), "Enter Crouching Sub-FSM");
        const NodeCanvasModel crouchCanvas = panel.BuildControllerCanvasModel();
        Check(crouchCanvas.Nodes.size() == 7u,
              "Lyra controller Crouching canvas shows CrouchIdle, CrouchStart, CrouchCycle, CrouchStop, CrouchPivot, CrouchTurnInPlace + external entry portal (7 nodes)");
        Check(panel.ExitToParentSubStateMachine(), "Exit Crouching back to Locomotion");
        Check(panel.EnterSubStateMachine("sub-lyra-standing"), "Enter Standing Sub-FSM");
        const NodeCanvasModel standCanvas = panel.BuildControllerCanvasModel();
        Check(standCanvas.Nodes.size() == 8u,
              "Lyra controller Standing canvas shows Idle, Start, Cycle, Stop, Pivot, TurnInPlace, IdleBreak + external entry portal (8 nodes)");
        Check(panel.ExitToParentSubStateMachine(), "Exit Standing back to Locomotion");
        Check(panel.ExitToParentSubStateMachine(), "Exit Locomotion back to Root");

        panel.StepControllerPreview(0.05f);
        Check(panel.GetControllerTelemetry().ActiveStateName == "Idle",
              "Lyra controller starts in Idle");

        // Idle -> Start -> Cycle -> Pivot -> Cycle -> Stop -> Idle
        panel.SetPreviewControllerParameterBool("IsMoving", true);
        panel.SetPreviewControllerParameterFloat("ForwardSpeed", 6.0f);
        panel.SetPreviewControllerParameterFloat("StrafeSpeed", 0.0f);
        panel.StepControllerPreview(0.05f);
        Check(panel.GetControllerTelemetry().ActiveStateName == "Start",
              "IsMoving=true transitions Idle -> Start");

        for (int i = 0; i < 40 && panel.GetControllerTelemetry().ActiveStateName != "Cycle"; ++i) {
            panel.StepControllerPreview(0.05f);
        }
        Check(panel.GetControllerTelemetry().ActiveStateName == "Cycle",
              "Start exits cleanly into Cycle");

        panel.SetPreviewControllerParameterBool("IsPivoting", true);
        panel.StepControllerPreview(0.05f);
        Check(panel.GetControllerTelemetry().ActiveStateName == "Pivot",
              "IsPivoting=true transitions Cycle -> Pivot");
        panel.SetPreviewControllerParameterBool("IsPivoting", false);
        for (int i = 0; i < 40 && panel.GetControllerTelemetry().ActiveStateName != "Cycle"; ++i) {
            panel.StepControllerPreview(0.05f);
        }
        Check(panel.GetControllerTelemetry().ActiveStateName == "Cycle",
              "Pivot exits cleanly back to Cycle");

        panel.SetPreviewControllerParameterBool("IsMoving", false);
        panel.SetPreviewControllerParameterFloat("StopForwardSpeed", 6.0f);
        panel.SetPreviewControllerParameterFloat("StopStrafeSpeed", 0.0f);
        panel.StepControllerPreview(0.05f);
        Check(panel.GetControllerTelemetry().ActiveStateName == "Stop",
              "IsMoving=false transitions Cycle -> Stop");
        for (int i = 0; i < 40 && panel.GetControllerTelemetry().ActiveStateName != "Idle"; ++i) {
            panel.StepControllerPreview(0.05f);
        }
        Check(panel.GetControllerTelemetry().ActiveStateName == "Idle",
              "Stop exits cleanly back to Idle");

        // Stationary CrouchEntry -> CrouchIdle -> CrouchStart -> CrouchCycle -> CrouchPivot -> CrouchCycle -> CrouchStop -> CrouchIdle -> CrouchExit -> Idle
        panel.SetPreviewControllerParameterBool("IsCrouching", true);
        panel.StepControllerPreview(0.05f);
        Check(panel.GetControllerTelemetry().ActiveStateName == "CrouchEntry",
              "IsCrouching=true (stationary) transitions Idle -> CrouchEntry");
        for (int i = 0; i < 40 && panel.GetControllerTelemetry().ActiveStateName != "CrouchIdle"; ++i) {
            panel.StepControllerPreview(0.05f);
        }
        Check(panel.GetControllerTelemetry().ActiveStateName == "CrouchIdle",
              "CrouchEntry exits cleanly into CrouchIdle");

        panel.SetPreviewControllerParameterBool("IsMoving", true);
        panel.SetPreviewControllerParameterFloat("ForwardSpeed", 3.0f);
        panel.SetPreviewControllerParameterFloat("StrafeSpeed", 0.0f);
        panel.StepControllerPreview(0.05f);
        Check(panel.GetControllerTelemetry().ActiveStateName == "CrouchStart",
              "IsMoving=true while crouching transitions CrouchIdle -> CrouchStart");
        for (int i = 0; i < 40 && panel.GetControllerTelemetry().ActiveStateName != "CrouchCycle"; ++i) {
            panel.StepControllerPreview(0.05f);
        }
        Check(panel.GetControllerTelemetry().ActiveStateName == "CrouchCycle",
              "CrouchStart exits cleanly into CrouchCycle");

        panel.SetPreviewControllerParameterBool("IsPivoting", true);
        panel.StepControllerPreview(0.05f);
        Check(panel.GetControllerTelemetry().ActiveStateName == "CrouchPivot",
              "IsPivoting=true transitions CrouchCycle -> CrouchPivot");
        panel.SetPreviewControllerParameterBool("IsPivoting", false);
        for (int i = 0; i < 60 && panel.GetControllerTelemetry().ActiveStateName != "CrouchCycle"; ++i) {
            panel.StepControllerPreview(0.05f);
        }
        Check(panel.GetControllerTelemetry().ActiveStateName == "CrouchCycle",
              "CrouchPivot exits cleanly back to CrouchCycle");

        panel.SetPreviewControllerParameterBool("IsMoving", false);
        panel.SetPreviewControllerParameterFloat("StopForwardSpeed", 3.0f);
        panel.SetPreviewControllerParameterFloat("StopStrafeSpeed", 0.0f);
        panel.StepControllerPreview(0.05f);
        Check(panel.GetControllerTelemetry().ActiveStateName == "CrouchStop",
              "IsMoving=false transitions CrouchCycle -> CrouchStop");
        for (int i = 0; i < 60 && panel.GetControllerTelemetry().ActiveStateName != "CrouchIdle"; ++i) {
            panel.StepControllerPreview(0.05f);
        }
        Check(panel.GetControllerTelemetry().ActiveStateName == "CrouchIdle",
              "CrouchStop exits cleanly back to CrouchIdle");

        panel.SetPreviewControllerParameterBool("IsCrouching", false);
        panel.StepControllerPreview(0.05f);
        Check(panel.GetControllerTelemetry().ActiveStateName == "CrouchExit",
              "IsCrouching=false (stationary) transitions CrouchIdle -> CrouchExit");
        for (int i = 0; i < 40 && panel.GetControllerTelemetry().ActiveStateName != "Idle"; ++i) {
            panel.StepControllerPreview(0.05f);
        }
        Check(panel.GetControllerTelemetry().ActiveStateName == "Idle",
              "CrouchExit exits cleanly back to Idle");

        // High-impulse ascending jump arc: JumpStart -> JumpStartLoop -> JumpApex -> FallLoop -> Land -> Idle
        panel.SetPreviewControllerParameterBool("IsGrounded", false);
        panel.SetPreviewControllerParameterFloat("VerticalVelocity", 6.0f);
        panel.StepControllerPreview(0.05f);
        Check(panel.GetControllerTelemetry().ActiveStateName == "JumpStart",
              "High jump starts in JumpStart");
        for (int i = 0; i < 12 && panel.GetControllerTelemetry().ActiveStateName == "JumpStart"; ++i) {
            panel.StepControllerPreview(0.05f);
        }
        Check(panel.GetControllerTelemetry().ActiveStateName == "JumpStartLoop",
              "Sustained upward jump transitions JumpStart -> JumpStartLoop");
        panel.SetPreviewControllerParameterFloat("VerticalVelocity", 1.0f);
        panel.StepControllerPreview(0.05f);
        Check(panel.GetControllerTelemetry().ActiveStateName == "JumpApex",
              "Transitions JumpStartLoop -> JumpApex when VerticalVelocity <= 2.0");
        panel.SetPreviewControllerParameterFloat("VerticalVelocity", -4.0f);
        panel.StepControllerPreview(0.05f);
        Check(panel.GetControllerTelemetry().ActiveStateName == "FallLoop",
              "Transitions JumpApex -> FallLoop when VerticalVelocity < -3.5");
        panel.SetPreviewControllerParameterBool("IsGrounded", true);
        panel.SetPreviewControllerParameterFloat("VerticalVelocity", 0.0f);
        panel.StepControllerPreview(0.05f);
        Check(panel.GetControllerTelemetry().ActiveStateName == "Land",
              "IsGrounded=true transitions FallLoop -> Land");
        for (int i = 0; i < 40 && panel.GetControllerTelemetry().ActiveStateName != "Idle"; ++i) {
            panel.StepControllerPreview(0.05f);
        }
        Check(panel.GetControllerTelemetry().ActiveStateName == "Idle",
              "High jump Land exits cleanly back to Idle");

        // Full high-drop jump arc: Locomotion -> InAir (AirEntryGate) -> JumpStart -> JumpApex -> FallLoop -> Land -> Locomotion (Idle)
        panel.SetPreviewControllerParameterBool("IsGrounded", false);
        panel.SetPreviewControllerParameterFloat("VerticalVelocity", 4.0f);
        panel.StepControllerPreview(0.05f);
        Check(panel.GetControllerTelemetry().ActiveStateName == "JumpStart",
              "Transitions to JumpStart via AirEntryGate when !IsGrounded & VerticalVelocity > 0.5");

        panel.SetPreviewControllerParameterFloat("VerticalVelocity", 1.0f);
        panel.StepControllerPreview(0.05f);
        Check(panel.GetControllerTelemetry().ActiveStateName == "JumpApex",
              "Transitions JumpStart -> JumpApex when VerticalVelocity <= 2.0");

        panel.SetPreviewControllerParameterFloat("VerticalVelocity", -4.0f);
        panel.StepControllerPreview(0.05f);
        Check(panel.GetControllerTelemetry().ActiveStateName == "FallLoop",
              "Transitions JumpApex -> FallLoop when VerticalVelocity < -3.5");

        panel.SetPreviewControllerParameterBool("IsGrounded", true);
        panel.SetPreviewControllerParameterFloat("VerticalVelocity", 0.0f);
        panel.StepControllerPreview(0.05f);
        Check(panel.GetControllerTelemetry().ActiveStateName == "Land",
              "IsGrounded=true transitions FallLoop -> Land");

        for (int i = 0; i < 40 && panel.GetControllerTelemetry().ActiveStateName != "Idle"; ++i) {
            panel.StepControllerPreview(0.05f);
        }
        Check(panel.GetControllerTelemetry().ActiveStateName == "Idle",
              "Land exits cleanly back to Idle");

        // Flat-ground short hop: JumpStart -> JumpApex -> Land -> Idle
        panel.SetPreviewControllerParameterBool("IsGrounded", false);
        panel.SetPreviewControllerParameterFloat("VerticalVelocity", 4.0f);
        panel.StepControllerPreview(0.05f);
        Check(panel.GetControllerTelemetry().ActiveStateName == "JumpStart",
              "Short hop starts in JumpStart");
        panel.SetPreviewControllerParameterFloat("VerticalVelocity", 1.0f);
        panel.StepControllerPreview(0.05f);
        Check(panel.GetControllerTelemetry().ActiveStateName == "JumpApex",
              "Short hop transitions JumpStart -> JumpApex");
        panel.SetPreviewControllerParameterBool("IsGrounded", true);
        panel.SetPreviewControllerParameterFloat("VerticalVelocity", 0.0f);
        panel.StepControllerPreview(0.05f);
        Check(panel.GetControllerTelemetry().ActiveStateName == "Land",
              "Short hop lands directly JumpApex -> Land when IsGrounded=true");
        for (int i = 0; i < 40 && panel.GetControllerTelemetry().ActiveStateName != "Idle"; ++i) {
            panel.StepControllerPreview(0.05f);
        }
        Check(panel.GetControllerTelemetry().ActiveStateName == "Idle",
              "Short hop Land exits cleanly back to Idle");

        // Wave 2: Standing Turn-in-Place (90/180 -> Idle)
        panel.SetPreviewControllerParameterInt("TurnInPlaceDir", -1);
        panel.StepControllerPreview(0.05f);
        Check(panel.GetControllerTelemetry().ActiveStateName == "TurnLeft90",
              "TurnInPlaceDir=-1 transitions Idle -> TurnLeft90");
        panel.SetPreviewControllerParameterInt("TurnInPlaceDir", 0);
        for (int i = 0; i < 65 && panel.GetControllerTelemetry().ActiveStateName != "Idle"; ++i) {
            panel.StepControllerPreview(0.05f);
        }
        Check(panel.GetControllerTelemetry().ActiveStateName == "Idle",
              "TurnLeft90 exits cleanly back to Idle");

        panel.SetPreviewControllerParameterInt("TurnInPlaceDir", 2);
        panel.StepControllerPreview(0.05f);
        Check(panel.GetControllerTelemetry().ActiveStateName == "TurnRight180",
              "TurnInPlaceDir=2 transitions Idle -> TurnRight180");
        panel.SetPreviewControllerParameterInt("TurnInPlaceDir", 0);
        for (int i = 0; i < 75 && panel.GetControllerTelemetry().ActiveStateName != "Idle"; ++i) {
            panel.StepControllerPreview(0.05f);
        }
        Check(panel.GetControllerTelemetry().ActiveStateName == "Idle",
              "TurnRight180 exits cleanly back to Idle");

        // Wave 2: Idle Breaks (Fidget / Scan -> Idle, and movement interrupt -> Start)
        panel.SetPreviewControllerParameterInt("IdleBreakIndex", 1);
        panel.StepControllerPreview(0.05f);
        Check(panel.GetControllerTelemetry().ActiveStateName == "IdleBreakFidget",
              "IdleBreakIndex=1 transitions Idle -> IdleBreakFidget");
        panel.SetPreviewControllerParameterInt("IdleBreakIndex", 0);
        panel.SetPreviewControllerParameterBool("IsMoving", true);
        panel.StepControllerPreview(0.05f);
        Check(panel.GetControllerTelemetry().ActiveStateName == "Start",
              "IsMoving=true interrupts IdleBreakFidget -> Start");
        panel.SetPreviewControllerParameterBool("IsMoving", false);
        for (int i = 0; i < 80 && panel.GetControllerTelemetry().ActiveStateName != "Idle"; ++i) {
            panel.StepControllerPreview(0.05f);
        }
        Check(panel.GetControllerTelemetry().ActiveStateName == "Idle",
              "Returns to Idle after IdleBreak interrupt");

        panel.SetPreviewControllerParameterInt("IdleBreakIndex", 2);
        panel.StepControllerPreview(0.05f);
        Check(panel.GetControllerTelemetry().ActiveStateName == "IdleBreakScan",
              "IdleBreakIndex=2 transitions Idle -> IdleBreakScan");
        panel.SetPreviewControllerParameterInt("IdleBreakIndex", 0);
        for (int i = 0; i < 120 && panel.GetControllerTelemetry().ActiveStateName != "Idle"; ++i) {
            panel.StepControllerPreview(0.10f);
        }
        Check(panel.GetControllerTelemetry().ActiveStateName == "Idle",
              "IdleBreakScan exits cleanly back to Idle");

        // Wave 2: Crouch Turn-in-Place (CrouchTurnLeft90 -> CrouchIdle)
        panel.SetPreviewControllerParameterBool("IsCrouching", true);
        panel.StepControllerPreview(0.05f);
        for (int i = 0; i < 40 && panel.GetControllerTelemetry().ActiveStateName != "CrouchIdle"; ++i) {
            panel.StepControllerPreview(0.05f);
        }
        Check(panel.GetControllerTelemetry().ActiveStateName == "CrouchIdle",
              "Enters CrouchIdle before CrouchTurn test");
        panel.SetPreviewControllerParameterInt("TurnInPlaceDir", -1);
        panel.StepControllerPreview(0.05f);
        Check(panel.GetControllerTelemetry().ActiveStateName == "CrouchTurnLeft90",
              "TurnInPlaceDir=-1 while crouching transitions CrouchIdle -> CrouchTurnLeft90");
        panel.SetPreviewControllerParameterInt("TurnInPlaceDir", 0);
        for (int i = 0; i < 75 && panel.GetControllerTelemetry().ActiveStateName != "CrouchIdle"; ++i) {
            panel.StepControllerPreview(0.05f);
        }
        Check(panel.GetControllerTelemetry().ActiveStateName == "CrouchIdle",
              "CrouchTurnLeft90 exits cleanly back to CrouchIdle");
        panel.SetPreviewControllerParameterBool("IsCrouching", false);
        panel.SetPreviewControllerParameterBool("IsMoving", true);
        panel.StepControllerPreview(0.05f);
        panel.SetPreviewControllerParameterBool("IsMoving", false);
        for (int i = 0; i < 80 && panel.GetControllerTelemetry().ActiveStateName != "Idle"; ++i) {
            panel.StepControllerPreview(0.05f);
        }

        // Wave 2: Moving landing interrupt (FallLoop -> Land -> Start) + JumpRecovery action
        panel.SetPreviewControllerParameterBool("IsGrounded", false);
        panel.SetPreviewControllerParameterFloat("VerticalVelocity", -4.0f);
        panel.StepControllerPreview(0.05f);
        Check(panel.GetControllerTelemetry().ActiveStateName == "FallLoop",
              "Enters FallLoop before moving landing test");
        panel.SetPreviewControllerParameterBool("IsGrounded", true);
        panel.SetPreviewControllerParameterFloat("VerticalVelocity", 0.0f);
        panel.StepControllerPreview(0.05f);
        Check(panel.GetControllerTelemetry().ActiveStateName == "Land",
              "Transitions FallLoop -> Land on touchdown");
        panel.SetPreviewControllerParameterBool("IsMoving", true);
        const ActionCommandResult recRes = panel.TriggerPreviewControllerAction("JumpRecovery");
        Check(recRes.Status == ActionCommandStatus::Accepted,
              "TriggerPreviewControllerAction('JumpRecovery') returns Accepted");
        panel.StepControllerPreview(0.05f);
        if (panel.GetControllerTelemetry().ActiveStateName == "Land") {
            panel.StepControllerPreview(0.05f);
        }
        Check(panel.GetControllerTelemetry().ActiveStateName == "Cycle",
              "IsMoving=true on Land exits directly to Cycle without launch crouch");

        FileSystem::SetAssetDirectory(prevAssetDir);
    }

} // namespace

int main() {
    std::cout << "[M58] Running KiteM58AnimationStudioSuiteTests...\n";
    TestSkeletalPreviewViewportFoundation();
    TestStudioShellLifecyclesAndMontageRouting();
    TestControlRigStudioWizardsAndBake();
    TestRetargetToolWizardAndBatchBake();
    TestFastAssetHeaderPeekAndNoRedundantReload();
    TestUE5StudioGizmoMathAndState();
    TestSkeletonTabErgonomicsAndHealth();
    TestAnimationsTabGroup1Upgrades();
    TestAnimationsTabGroup2Upgrades();
    TestAnimatorTabGroup0Fixes();
    TestAnimatorTabGroup1Upgrades();
    TestAnimatorTabGroup2MotionMatching();
    TestAnimatorFSMReadabilityAndSoloPreview();
    TestLyraMannySimplifiedController();
    if (g_Failures != 0) {
        std::cerr << "[M58] FAILED with " << g_Failures << " error(s).\n";
        return 1;
    }
    std::cout << "[M58] PASS\n";
    return 0;
}
