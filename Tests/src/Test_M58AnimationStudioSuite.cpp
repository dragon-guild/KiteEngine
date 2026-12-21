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

        shelfPanel.SetSelectedBoneName("Spine");
        shelfPanel.SetStudioFKBoneOverride("Spine", glm::vec3(0.0f),
            glm::angleAxis(glm::radians(25.0f), glm::vec3(0.0f, 1.0f, 0.0f)), false, true);
        Check(shelfPanel.HasAnyStudioFKBoneOverrides(), "Studio FK override recorded");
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

} // namespace

int main() {
    std::cout << "[M58] Running KiteM58AnimationStudioSuiteTests...\n";
    TestSkeletalPreviewViewportFoundation();
    TestStudioShellLifecyclesAndMontageRouting();
    TestControlRigStudioWizardsAndBake();
    if (g_Failures != 0) {
        std::cerr << "[M58] FAILED with " << g_Failures << " error(s).\n";
        return 1;
    }
    std::cout << "[M58] PASS\n";
    return 0;
}
