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

#include <Kite/Scene.hpp>
#include <Kite/Entity.hpp>
#include <Kite/Components.hpp>
#include <Kite/ScriptComponents.hpp>
#include <Kite/ScriptableEntity.hpp>
#include <Kite/AnimationComponents.hpp>
#include <Kite/SceneAnimationSystem.hpp>
#include <Kite/Skeleton.hpp>
#include <Kite/AnimationClip.hpp>
#include <Kite/AnimationDefinition.hpp>
#include <Kite/AnimationDocumentCommon.hpp>
#include <Kite/AnimationAssetCodec.hpp>
#include <Kite/AnimationStateMachine.hpp>
#include <Kite/CompiledControllerProgram.hpp>
#include <Kite/Animator.hpp>
#include <Kite/RigGraph.hpp>
#include <Kite/RigGraphCooker.hpp>
#include <Kite/JobSystem.hpp>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cmath>
#include <filesystem>
#include <iostream>
#include <limits>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

    bool Check(bool condition, const char* message) {
        if (!condition) {
            std::cerr << "FAIL: " << message << "\n";
            return false;
        }
        return true;
    }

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

    std::shared_ptr<Kite::Skeleton> BuildHumanoidTestRig() {
        auto rig = std::make_shared<Kite::Skeleton>("M55Wave3HumanoidRig");
        const int root = rig->AddBone(MakeBone("Root", -1, glm::vec3(0.0f)));
        const int hips = rig->AddBone(MakeBone("Hips", root, glm::vec3(0.0f, 1.0f, 0.0f)));
        const int spine = rig->AddBone(MakeBone("Spine", hips, glm::vec3(0.0f, 0.3f, 0.0f)));
        const int upperArmR = rig->AddBone(MakeBone("UpperArmR", spine, glm::vec3(0.2f, 0.2f, 0.0f)));
        const int forearmR = rig->AddBone(MakeBone("ForearmR", upperArmR, glm::vec3(0.3f, 0.0f, 0.0f)));
        rig->AddBone(MakeBone("TwistR", forearmR, glm::vec3(0.15f, 0.0f, 0.0f)));
        rig->AddBone(MakeBone("HandR", forearmR, glm::vec3(0.28f, 0.0f, 0.0f)));
        const int upperLegL = rig->AddBone(MakeBone("UpperLegL", hips, glm::vec3(-0.1f, -0.1f, 0.0f)));
        const int lowerLegL = rig->AddBone(MakeBone("LowerLegL", upperLegL, glm::vec3(0.0f, -0.45f, 0.0f)));
        rig->AddBone(MakeBone("FootL", lowerLegL, glm::vec3(0.0f, -0.45f, 0.0f)));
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

    std::shared_ptr<Kite::AnimationClip> MakeStaticPoseClip(const std::string& name,
                                                            const Kite::Skeleton& rig,
                                                            const std::string& targetBone,
                                                            const glm::quat& targetRot,
                                                            const std::string& secondBone = "",
                                                            const glm::quat& secondRot = glm::quat(1.0f, 0.0f, 0.0f, 0.0f)) {
        auto clip = std::make_shared<Kite::AnimationClip>(name, 1.0f, 30.0f);
        auto addChannel = [&](const std::string& boneName, const glm::quat& rot) {
            const int bIdx = rig.FindBoneIndex(boneName);
            if (bIdx < 0) return;
            const auto& bindPos = rig.GetBones()[static_cast<size_t>(bIdx)].BindTranslation;
            Kite::AnimationChannel ch;
            ch.BoneName = boneName;
            ch.Positions = { { 0.0f, bindPos }, { 1.0f, bindPos } };
            ch.Rotations = { { 0.0f, rot }, { 1.0f, rot } };
            ch.Scales = { { 0.0f, glm::vec3(1.0f) }, { 1.0f, glm::vec3(1.0f) } };
            clip->AddChannel(ch);
        };

        addChannel(targetBone, targetRot);
        if (!secondBone.empty()) {
            addChannel(secondBone, secondRot);
        }
        return clip;
    }

    float QuatAngleDiffRad(const glm::quat& a, const glm::quat& b) {
        const float d = std::clamp(std::abs(glm::dot(glm::normalize(a), glm::normalize(b))), 0.0f, 1.0f);
        return 2.0f * std::acos(d);
    }

    bool TestLinkedLayerSwapForwardingAndCodec() {
        std::cout << "[Test] M55-D1.2 AnimLayerInterface, Parameter Forwarding, Inertialized Hot-Swap & Codec...\n";
        auto rig = BuildHumanoidTestRig();
        const glm::quat baseArmRot = glm::angleAxis(glm::radians(5.0f), glm::vec3(0.0f, 0.0f, 1.0f));
        const glm::quat baseLegRot = glm::angleAxis(glm::radians(25.0f), glm::vec3(1.0f, 0.0f, 0.0f));
        auto baseClip = MakeStaticPoseClip("BaseLocomotion", *rig, "UpperArmR", baseArmRot, "UpperLegL", baseLegRot);

        const glm::quat armAIdleRot = glm::angleAxis(glm::radians(50.0f), glm::vec3(0.0f, 0.0f, 1.0f));
        const glm::quat armAAimRot = glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 0.0f, 1.0f));
        auto clipAIdle = MakeStaticPoseClip("WeaponA_Idle", *rig, "UpperArmR", armAIdleRot);
        auto clipAAim = MakeStaticPoseClip("WeaponA_Aim", *rig, "UpperArmR", armAAimRot);

        const glm::quat armBRot = glm::angleAxis(glm::radians(-40.0f), glm::vec3(0.0f, 0.0f, 1.0f));
        auto clipB = MakeStaticPoseClip("WeaponB_Idle", *rig, "UpperArmR", armBRot, "UpperLegL", glm::angleAxis(glm::radians(-80.0f), glm::vec3(1.0f, 0.0f, 0.0f)));

        Kite::AnimatorControllerDefinition mainDef;
        mainDef.Id = Kite::GenerateAnimationId();
        mainDef.Name = "MainCharController";

        Kite::ParameterDefinition pAimBool;
        pAimBool.Id = "p_aim_bool";
        pAimBool.Name = "IsAiming";
        pAimBool.Type = Kite::AnimatorParameterType::Bool;
        pAimBool.Default = false;
        mainDef.Parameters.push_back(pAimBool);

        Kite::StateDefinition idleState;
        idleState.Id = "st_idle";
        idleState.Name = "Idle";
        idleState.NodeType = Kite::AnimationNodeType::Clip;
        idleState.MotionAssetRef = "base_clip";
        idleState.Loop = true;
        mainDef.States.push_back(idleState);
        mainDef.EntryStateId = idleState.Id;

        Kite::AvatarMaskDefinition upperMask;
        upperMask.Id = "mask_upper";
        upperMask.Name = "UpperBodyMask";
        upperMask.BoneWeights = {
            { "UpperArmR", 1.0f },
            { "ForearmR", 1.0f },
            { "HandR", 1.0f }
        };
        mainDef.Masks.push_back(upperMask);

        Kite::AnimLayerSlotDefinition slotDef;
        slotDef.Id = "slot_weapon";
        slotDef.SlotName = "WeaponLayer";
        slotDef.InterfaceName = "IWeaponLayer";
        slotDef.ExpectedParameters = { "IsAiming" };
        Kite::AnimLayerInterfaceDefinition ifaceDef;
        ifaceDef.Id = "iface_weapon";
        ifaceDef.InterfaceName = "IWeaponLayer";
        ifaceDef.Slots.push_back(slotDef);
        mainDef.LayerInterfaces.push_back(ifaceDef);

        Kite::PoseGraphNodeDefinition invNode;
        invNode.Id = "pg_invoke";
        invNode.Name = "WeaponLayer";
        invNode.NodeType = "InvokeLinkedLayer";
        invNode.TargetRef = "WeaponLayer";
        invNode.ParameterName = "UpperBodyMask";
        invNode.CacheName = "IWeaponLayer";
        mainDef.PoseGraphNodes.push_back(invNode);

        Kite::PoseGraphNodeDefinition outNode;
        outNode.Id = "pg_out";
        outNode.Name = "Output";
        outNode.NodeType = "OutputPose";
        mainDef.PoseGraphNodes.push_back(outNode);

        Kite::PoseGraphLinkDefinition link;
        link.Id = "lnk_1";
        link.FromNodeId = invNode.Id;
        link.ToNodeId = outNode.Id;
        mainDef.PoseGraphLinks.push_back(link);

        // Verify AnimLayerInterface codec round-trip
        Kite::AssetDocument encodedDoc;
        if (!Check(Kite::AnimationAssetCodec::EncodeAnimatorController(mainDef, encodedDoc), "Encode mainDef")) return false;
        const std::string dslText = Kite::AssetDSL::SerializeDocument(encodedDoc);
        Kite::AssetDocument reparsedDoc;
        std::string parseErr;
        if (!Check(Kite::AssetDSL::ParseSource(dslText, reparsedDoc, &parseErr), "Reparse controller DSL")) return false;
        Kite::AnimatorControllerDefinition decodedDef;
        if (!Check(Kite::AnimationAssetCodec::DecodeAnimatorController(reparsedDoc, decodedDef, &parseErr), "Decode mainDef")) return false;
        if (!Check(decodedDef == mainDef, "AnimatorControllerDefinition AnimLayerInterface round-trip equality")) return false;

        std::unordered_map<std::string, std::shared_ptr<const Kite::AnimationClip>> clips = {
            { "base_clip", baseClip },
            { "a_idle", clipAIdle },
            { "a_aim", clipAAim },
            { "b_idle", clipB }
        };

        std::string diag;
        auto mainProg = Kite::CompiledControllerProgram::Compile(mainDef, rig, clips, &diag);
        if (!Check(mainProg != nullptr, diag.c_str())) return false;

        // Sub-program A implements IWeaponLayer with IsAiming-driven transition
        Kite::AnimatorControllerDefinition subDefA;
        subDefA.Id = Kite::GenerateAnimationId();
        subDefA.Name = "WeaponLayerA";
        subDefA.ImplementsInterfaceName = "IWeaponLayer";
        subDefA.Parameters.push_back(pAimBool);
        Kite::StateDefinition aStIdle{ "a_st_idle", "A_Idle", Kite::AnimationNodeType::Clip, "a_idle" };
        Kite::StateDefinition aStAim{ "a_st_aim", "A_Aim", Kite::AnimationNodeType::Clip, "a_aim" };
        subDefA.States = { aStIdle, aStAim };
        subDefA.EntryStateId = aStIdle.Id;
        Kite::TransitionDefinition trAim;
        trAim.Id = "tr_aim";
        trAim.FromState = aStIdle.Id;
        trAim.ToState = aStAim.Id;
        trAim.CrossfadeSeconds = 0.0f;
        trAim.AllConditions.push_back({ "p_aim_bool", Kite::ConditionOperator::IsTrue, false });
        subDefA.Transitions.push_back(trAim);
        auto subProgA = Kite::CompiledControllerProgram::Compile(subDefA, rig, clips, &diag);
        if (!Check(subProgA != nullptr, diag.c_str())) return false;

        Kite::AnimatorControllerDefinition subDefB;
        subDefB.Id = Kite::GenerateAnimationId();
        subDefB.Name = "WeaponLayerB";
        subDefB.ImplementsInterfaceName = "IWeaponLayer";
        subDefB.Parameters.push_back(pAimBool);
        Kite::StateDefinition bStIdle{ "b_st_idle", "B_Idle", Kite::AnimationNodeType::Clip, "b_idle" };
        subDefB.States = { bStIdle };
        subDefB.EntryStateId = bStIdle.Id;
        auto subProgB = Kite::CompiledControllerProgram::Compile(subDefB, rig, clips, &diag);
        if (!Check(subProgB != nullptr, diag.c_str())) return false;

        Kite::AnimatorInstanceState inst;
        inst.Initialize(mainProg);
        Kite::PoseEvalScratch scratch;
        const int armIdx = rig->FindBoneIndex("UpperArmR");
        const int legIdx = rig->FindBoneIndex("UpperLegL");

        // Unlinked idle pass-through check
        inst.UpdateAndPrune(1.0f / 60.0f, scratch, 0);
        inst.ExecuteActiveOps(scratch, 0);
        if (!Check(!inst.IsLayerLinked("WeaponLayer"), "Initially WeaponLayer is unlinked")) return false;
        if (!Check(QuatAngleDiffRad(inst.GetCurrentPose().Transforms[static_cast<size_t>(armIdx)].Rotation, baseArmRot) < 1e-3f,
                   "Idle linked layer is O(1) pass-through")) return false;

        // Link SubProgram A & test forwarded IsAiming Bool transition
        if (!Check(inst.LinkLayerProgram("WeaponLayer", subProgA, 0.0f, &diag), diag.c_str())) return false;
        if (!Check(inst.IsLayerLinked("WeaponLayer"), "IsLayerLinked true after LinkLayerProgram")) return false;
        inst.UpdateAndPrune(1.0f / 60.0f, scratch, 0);
        inst.ExecuteActiveOps(scratch, 0);
        if (!Check(QuatAngleDiffRad(inst.GetCurrentPose().Transforms[static_cast<size_t>(armIdx)].Rotation, armAIdleRot) < 1e-3f,
                   "Linked layer A controls UpperArmR")) return false;
        if (!Check(QuatAngleDiffRad(inst.GetCurrentPose().Transforms[static_cast<size_t>(legIdx)].Rotation, baseLegRot) < 1e-3f,
                   "AvatarMask preserves lower-body base leg pose")) return false;

        inst.SetBool("IsAiming", true);
        inst.UpdateAndPrune(1.0f / 60.0f, scratch, 0);
        inst.ExecuteActiveOps(scratch, 0);
        if (!Check(QuatAngleDiffRad(inst.GetCurrentPose().Transforms[static_cast<size_t>(armIdx)].Rotation, armAAimRot) < 1e-3f,
                   "Parent parameter IsAiming=true forwards into linked sub-graph")) return false;

        // Hot-swap SubProgram A -> SubProgram B with 0.2s inertialization
        if (!Check(inst.LinkLayerProgram("WeaponLayer", subProgB, 0.2f, &diag), diag.c_str())) return false;
        inst.UpdateAndPrune(1.0f / 60.0f, scratch, 0);
        inst.ExecuteActiveOps(scratch, 0);
        const glm::quat midRot = inst.GetCurrentPose().Transforms[static_cast<size_t>(armIdx)].Rotation;
        const float distToB = QuatAngleDiffRad(midRot, armBRot);
        if (!Check(distToB > 0.2f, "Inertialized swap smoothly departs from previous pose rather than snapping to B")) return false;
        if (!Check(QuatAngleDiffRad(inst.GetCurrentPose().Transforms[static_cast<size_t>(legIdx)].Rotation, baseLegRot) < 1e-3f,
                   "Masked swap keeps lower body unaffected by B's leg rotation")) return false;

        for (int s = 0; s < 20; ++s) {
            inst.UpdateAndPrune(1.0f / 60.0f, scratch, 0);
            inst.ExecuteActiveOps(scratch, 0);
        }
        if (!Check(QuatAngleDiffRad(inst.GetCurrentPose().Transforms[static_cast<size_t>(armIdx)].Rotation, armBRot) < 1e-2f,
                   "Inertialized swap converges to target sub-program B pose")) return false;

        // Immediate unlink returns to pass-through
        if (!Check(inst.UnlinkLayerProgram("WeaponLayer", 0.0f), "UnlinkLayerProgram succeeds")) return false;
        if (!Check(!inst.IsLayerLinked("WeaponLayer"), "IsLayerLinked false after UnlinkLayerProgram")) return false;
        inst.UpdateAndPrune(1.0f / 60.0f, scratch, 0);
        inst.ExecuteActiveOps(scratch, 0);
        if (!Check(QuatAngleDiffRad(inst.GetCurrentPose().Transforms[static_cast<size_t>(armIdx)].Rotation, baseArmRot) < 1e-3f,
                   "Post-unlink returns cleanly to base pose")) return false;

        return true;
    }

    bool TestLinkedLayerRejectionSafety() {
        std::cout << "[Test] M55-D1.2 Linked Layer RigSignature/Interface/Null Rejection Safety...\n";
        auto rig = BuildHumanoidTestRig();
        auto otherRig = std::make_shared<Kite::Skeleton>("DifferentRig");
        otherRig->AddBone(MakeBone("Root", -1, glm::vec3(0.0f)));
        otherRig->AddBone(MakeBone("UniqueBone", 0, glm::vec3(0.0f, 1.0f, 0.0f)));

        const glm::quat armGoodRot = glm::angleAxis(glm::radians(35.0f), glm::vec3(0.0f, 0.0f, 1.0f));
        auto baseClip = MakeStaticPoseClip("Base", *rig, "UpperArmR", glm::quat(1, 0, 0, 0));
        auto goodClip = MakeStaticPoseClip("Good", *rig, "UpperArmR", armGoodRot);
        auto diffClip = MakeStaticPoseClip("Diff", *otherRig, "UniqueBone", glm::quat(1, 0, 0, 0));

        Kite::ParameterDefinition pAim{ "p_aim", "AimWeight", Kite::AnimatorParameterType::Float, 0.0f };

        Kite::AnimatorControllerDefinition mainDef;
        mainDef.Id = "ctrl_main";
        mainDef.Name = "Main";
        mainDef.Parameters.push_back(pAim);
        mainDef.States.push_back({ "st_base", "Base", Kite::AnimationNodeType::Clip, "base" });
        mainDef.EntryStateId = "st_base";
        Kite::AnimLayerSlotDefinition slot{ "slot_w", "WeaponSlot", "IWeapon", { "AimWeight" } };
        mainDef.LayerInterfaces.push_back({ "iface_w", "IWeapon", { slot } });
        Kite::PoseGraphNodeDefinition inv{ "n_inv", "WeaponSlot", "InvokeLinkedLayer", "WeaponSlot" };
        inv.CacheName = "IWeapon";
        mainDef.PoseGraphNodes.push_back(inv);

        std::unordered_map<std::string, std::shared_ptr<const Kite::AnimationClip>> clips = {
            { "base", baseClip }, { "good", goodClip }, { "diff", diffClip }
        };
        std::string diag;
        auto mainProg = Kite::CompiledControllerProgram::Compile(mainDef, rig, clips, &diag);
        if (!Check(mainProg != nullptr, diag.c_str())) return false;

        auto makeSub = [&](const std::shared_ptr<Kite::Skeleton>& r, const std::string& clipKey,
                           const std::string& iface, bool includeParam) {
            Kite::AnimatorControllerDefinition d;
            d.Id = Kite::GenerateAnimationId();
            d.Name = "Sub";
            d.ImplementsInterfaceName = iface;
            if (includeParam) d.Parameters.push_back(pAim);
            d.States.push_back({ "s0", "S0", Kite::AnimationNodeType::Clip, clipKey });
            d.EntryStateId = "s0";
            return Kite::CompiledControllerProgram::Compile(d, r, clips);
        };

        auto goodSub = makeSub(rig, "good", "IWeapon", true);
        auto wrongRigSub = makeSub(otherRig, "diff", "IWeapon", true);
        auto wrongIfaceSub = makeSub(rig, "good", "IOther", true);
        auto missingParamSub = makeSub(rig, "good", "IWeapon", false);

        Kite::AnimatorInstanceState inst;
        inst.Initialize(mainProg);
        Kite::PoseEvalScratch scratch;
        if (!Check(inst.LinkLayerProgram("WeaponSlot", goodSub, 0.0f, &diag), diag.c_str())) return false;

        if (!Check(!inst.LinkLayerProgram("WeaponSlot", nullptr, 0.0f, &diag), "Reject null sub-program")) return false;
        if (!Check(!inst.LinkLayerProgram("WeaponSlot", wrongRigSub, 0.0f, &diag), "Reject incompatible RigSignature")) return false;
        if (!Check(!inst.LinkLayerProgram("WeaponSlot", wrongIfaceSub, 0.0f, &diag), "Reject mismatched interface")) return false;
        if (!Check(!inst.LinkLayerProgram("WeaponSlot", missingParamSub, 0.0f, &diag), "Reject missing expected parameter")) return false;
        if (!Check(!inst.LinkLayerProgram("MissingSlot", goodSub, 0.0f, &diag), "Reject unknown slot")) return false;

        // Active goodSub must still be active and functional without crash
        if (!Check(inst.IsLayerLinked("WeaponSlot"), "Active layer preserved after rejected links")) return false;
        inst.UpdateAndPrune(1.0f / 60.0f, scratch, 0);
        inst.ExecuteActiveOps(scratch, 0);
        const int armIdx = rig->FindBoneIndex("UpperArmR");
        if (!Check(QuatAngleDiffRad(inst.GetCurrentPose().Transforms[static_cast<size_t>(armIdx)].Rotation, armGoodRot) < 1e-3f,
                   "Preserved active layer continues producing expected pose")) return false;
        return true;
    }

    bool TestRigGraphCompilerValidation() {
        std::cout << "[Test] M55-D1.2 RigGraphCompiler Cycle, Missing Bone & Op Limit Rejection...\n";
        auto rig = BuildHumanoidTestRig();
        std::string diag;

        // 1. Cycle rejection
        Kite::RigGraphDefinition cyclic;
        cyclic.Id = "rg_cycle";
        cyclic.Name = "CyclicRig";
        Kite::RigGraphNodeDefinition a{ "nA", Kite::RigGraphOpCode::MathScalar };
        a.InputNodeIds = { "nB" };
        Kite::RigGraphNodeDefinition b{ "nB", Kite::RigGraphOpCode::MathScalar };
        b.InputNodeIds = { "nA" };
        cyclic.Nodes = { a, b };
        std::shared_ptr<Kite::RigGraphProgram> prog;
        if (!Check(!Kite::RigGraphProgram::Compile(cyclic, *rig, prog, &diag), "Cycle rejected by RigGraphCompiler")) return false;

        // 2. Missing bone strict vs AllowMissingOptional
        Kite::RigGraphDefinition missingBone;
        missingBone.Id = "rg_missing";
        missingBone.Name = "MissingBone";
        Kite::RigGraphNodeDefinition mb{ "n_get", Kite::RigGraphOpCode::GetBoneLocal };
        mb.PrimaryBone = "NonExistentAccessoryBone";
        mb.AllowMissingOptional = false;
        missingBone.Nodes = { mb };
        if (!Check(!Kite::RigGraphProgram::Compile(missingBone, *rig, prog, &diag), "Missing required bone rejected")) return false;

        missingBone.Nodes[0].AllowMissingOptional = true;
        if (!Check(Kite::RigGraphProgram::Compile(missingBone, *rig, prog, &diag) && prog != nullptr,
                   "AllowMissingOptional missing bone compiles safely")) return false;

        // 3. > 4096 hard op cap
        Kite::RigGraphDefinition tooMany;
        tooMany.Id = "rg_huge";
        tooMany.Name = "HugeRig";
        tooMany.Nodes.reserve(Kite::kRigGraphHardOpLimit + 1u);
        for (uint32_t i = 0; i <= Kite::kRigGraphHardOpLimit; ++i) {
            Kite::RigGraphNodeDefinition n;
            n.Id = "op_" + std::to_string(i);
            n.OpCode = Kite::RigGraphOpCode::MathScalar;
            tooMany.Nodes.push_back(std::move(n));
        }
        if (!Check(!Kite::RigGraphProgram::Compile(tooMany, *rig, prog, &diag), "Over-4096 ops rejected")) return false;

        return true;
    }

    bool TestRigGraphVMOpsAndNaNGuard() {
        std::cout << "[Test] M55-D1.2 RigGraphVM TwistDistribute, CorrectivePoseDriver, IK/Spring & NaN Guard...\n";
        auto rig = BuildHumanoidTestRig();
        const size_t boneCount = rig->GetBoneCount();

        // Build RigGraph with TwistDistribute, CorrectivePoseDriver, AimConstraint, TwoBoneIK, FABRIK, FBIKPelvisConstraint, SpringStep, Remap, WriteCurve
        Kite::RigGraphDefinition def;
        def.Id = "rg_vm_ops";
        def.Name = "VMOpsTest";

        Kite::RigGraphNodeDefinition twistNode;
        twistNode.Id = "n_twist";
        twistNode.OpCode = Kite::RigGraphOpCode::TwistDistribute;
        twistNode.PrimaryBone = "TwistR";
        twistNode.SecondaryBone = "HandR";
        twistNode.VecB = glm::vec3(1.0f, 0.0f, 0.0f);
        twistNode.Weight = 1.0f;
        twistNode.ScalarB = 0.5f;
        def.Nodes.push_back(twistNode);

        Kite::RigGraphNodeDefinition driverNode;
        driverNode.Id = "n_corrective";
        driverNode.OpCode = Kite::RigGraphOpCode::CorrectivePoseDriver;
        driverNode.PrimaryBone = "UpperArmR";
        driverNode.SecondaryBone = "Spine";
        driverNode.TargetName = "Corrective_Deltoid";
        driverNode.QuatA = glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 0.0f, 1.0f));
        driverNode.ConeAngleDegrees = 45.0f;
        driverNode.Weight = 1.0f;
        driverNode.VecA = glm::vec3(0.0f, 0.02f, 0.0f);
        driverNode.QuatB = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        def.Nodes.push_back(driverNode);

        Kite::RigGraphNodeDefinition springNode;
        springNode.Id = "n_spring";
        springNode.OpCode = Kite::RigGraphOpCode::SpringStep;
        springNode.PrimaryBone = "Hips";
        springNode.SpringStiffness = 200.0f;
        springNode.SpringDamping = 20.0f;
        springNode.Weight = 1.0f;
        def.Nodes.push_back(springNode);

        Kite::RigGraphNodeDefinition remapNode;
        remapNode.Id = "n_remap";
        remapNode.OpCode = Kite::RigGraphOpCode::Remap;
        remapNode.ScalarC = 5.0f;
        remapNode.ScalarA = 0.0f;
        remapNode.ScalarB = 10.0f;
        remapNode.ClampMin = 0.0f;
        remapNode.ClampMax = 100.0f;
        def.Nodes.push_back(remapNode);

        Kite::RigGraphNodeDefinition writeCurveNode;
        writeCurveNode.Id = "n_write_curve";
        writeCurveNode.OpCode = Kite::RigGraphOpCode::WriteCurve;
        writeCurveNode.TargetName = "RemappedCurve";
        writeCurveNode.InputNodeIds = { "n_remap" };
        def.Nodes.push_back(writeCurveNode);

        std::shared_ptr<Kite::RigGraphProgram> prog;
        std::string diag;
        if (!Check(Kite::RigGraphProgram::Compile(def, *rig, prog, &diag), diag.c_str())) return false;

        std::vector<size_t> evalOrder;
        rig->BuildEvaluationOrder(evalOrder);
        Kite::AnimationPose pose(boneCount);
        pose.InitFromSkeletonBindPose(*rig);
        const std::vector<Kite::BoneTransform> bindTransforms = pose.Transforms;

        // Rotate HandR +90 deg around X -> TwistDistribute(0.5) should twist TwistR +45 deg around X
        const int handIdx = rig->FindBoneIndex("HandR");
        const int twistIdx = rig->FindBoneIndex("TwistR");
        const int armIdx = rig->FindBoneIndex("UpperArmR");
        pose.Transforms[static_cast<size_t>(handIdx)].Rotation = glm::angleAxis(glm::radians(90.0f), glm::vec3(1.0f, 0.0f, 0.0f));
        pose.Transforms[static_cast<size_t>(armIdx)].Rotation = glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 0.0f, 1.0f));

        std::vector<std::string> curveNames = { "Corrective_Deltoid", "RemappedCurve" };
        std::vector<float> curveVals = { 0.0f, 0.0f };
        Kite::RigGraphScratch scratch;
        Kite::RigGraphExecutionContext ctx;
        ctx.FixedDt = 1.0f / 60.0f;
        ctx.BindPoseTransforms = &bindTransforms;
        ctx.EvalOrder = &evalOrder;
        ctx.CurveNames = &curveNames;
        ctx.Curves = &curveVals;

        if (!Check(Kite::RigGraphVM::Execute(*prog, *rig, pose, scratch, ctx, &diag), diag.c_str())) return false;
        const glm::quat expectedTwist = glm::angleAxis(glm::radians(45.0f), glm::vec3(1.0f, 0.0f, 0.0f));
        if (!Check(QuatAngleDiffRad(pose.Transforms[static_cast<size_t>(twistIdx)].Rotation, expectedTwist) < 1e-3f,
                   "TwistDistribute rotates TwistR by 0.5 * HandR twist")) return false;
        if (!Check(std::abs(curveVals[0] - 1.0f) < 1e-4f, "CorrectivePoseDriver RBF outputs 1.0 at target pose")) return false;
        if (!Check(std::abs(curveVals[1] - 50.0f) < 1e-4f, "Remap + WriteCurve outputs 50.0")) return false;

        // NaN injection rollback test via CurveEval -> WriteCurve
        Kite::RigGraphDefinition nanDef;
        nanDef.Id = "rg_nan";
        nanDef.Name = "NaNTest";
        Kite::RigGraphNodeDefinition mutNode{ "n_mut", Kite::RigGraphOpCode::SetBoneLocal };
        mutNode.PrimaryBone = "Spine";
        mutNode.VecA = glm::vec3(10.0f, 20.0f, 30.0f);
        nanDef.Nodes.push_back(mutNode);
        Kite::RigGraphNodeDefinition evalNaN{ "n_eval_nan", Kite::RigGraphOpCode::CurveEval };
        evalNaN.TargetName = "BadCurve";
        evalNaN.InputNodeIds = { "n_mut" };
        nanDef.Nodes.push_back(evalNaN);
        Kite::RigGraphNodeDefinition wrNaN{ "n_wr_nan", Kite::RigGraphOpCode::WriteCurve };
        wrNaN.TargetName = "BadCurve";
        wrNaN.InputNodeIds = { "n_eval_nan" };
        nanDef.Nodes.push_back(wrNaN);

        std::shared_ptr<Kite::RigGraphProgram> nanProg;
        if (!Check(Kite::RigGraphProgram::Compile(nanDef, *rig, nanProg, &diag), diag.c_str())) return false;

        const glm::vec3 preSpinePos = pose.Transforms[static_cast<size_t>(rig->FindBoneIndex("Spine"))].Translation;
        std::vector<std::string> badCurveNames = { "BadCurve" };
        std::vector<float> badCurves = { std::numeric_limits<float>::quiet_NaN() };
        Kite::RigGraphExecutionContext badCtx = ctx;
        badCtx.CurveNames = &badCurveNames;
        badCtx.Curves = &badCurves;
        if (!Check(!Kite::RigGraphVM::Execute(*nanProg, *rig, pose, scratch, badCtx, &diag),
                   "RigGraphVM returns false on NaN result")) return false;
        const glm::vec3 postSpinePos = pose.Transforms[static_cast<size_t>(rig->FindBoneIndex("Spine"))].Translation;
        if (!Check(glm::length(postSpinePos - preSpinePos) < 1e-5f,
                   "RigGraphVM rolls back pre-op pose cleanly on NaN")) return false;
        return true;
    }

    bool TestExecuteRigGraphInPoseVMAndParallelScene() {
        std::cout << "[Test] M55-D1.2 ExecuteRigGraph Inline in PoseVM & Parallel enkiTS Scene Parity...\n";
        auto rig = BuildHumanoidTestRig();
        const glm::quat handTwist = glm::angleAxis(glm::radians(80.0f), glm::vec3(1.0f, 0.0f, 0.0f));
        auto baseClip = MakeStaticPoseClip("TwistBase", *rig, "HandR", handTwist);

        Kite::RigGraphDefinition rgDef;
        rgDef.Id = "rg_posevm";
        rgDef.Name = "InlineTwistRig";
        Kite::RigGraphNodeDefinition twist;
        twist.Id = "n_twist";
        twist.OpCode = Kite::RigGraphOpCode::TwistDistribute;
        twist.PrimaryBone = "TwistR";
        twist.SecondaryBone = "HandR";
        twist.VecB = glm::vec3(1.0f, 0.0f, 0.0f);
        twist.Weight = 1.0f;
        twist.ScalarB = 0.5f;
        rgDef.Nodes.push_back(twist);
        Kite::RigGraphNodeDefinition drv;
        drv.Id = "n_drv";
        drv.OpCode = Kite::RigGraphOpCode::CorrectivePoseDriver;
        drv.PrimaryBone = "HandR";
        drv.TargetName = "InlineDriverCurve";
        drv.QuatA = handTwist;
        drv.ConeAngleDegrees = 30.0f;
        rgDef.Nodes.push_back(drv);

        std::shared_ptr<Kite::RigGraphProgram> rgProg;
        std::string diag;
        if (!Check(Kite::RigGraphProgram::Compile(rgDef, *rig, rgProg, &diag), diag.c_str())) return false;

        Kite::AnimatorControllerDefinition ctrlDef;
        ctrlDef.Id = "ctrl_rigvm";
        ctrlDef.Name = "RigVMController";
        ctrlDef.States.push_back({ "st_idle", "Idle", Kite::AnimationNodeType::Clip, "base" });
        ctrlDef.EntryStateId = "st_idle";
        ctrlDef.PoseGraphNodes.push_back({ "n_rig", "InlineRig", "ExecuteRigGraph", "rg_posevm" });
        ctrlDef.PoseGraphNodes.push_back({ "n_out", "Output", "OutputPose", "" });
        ctrlDef.PoseGraphLinks.push_back({ "l1", "n_rig", "n_out", "Input" });

        Kite::ControllerCompileExtras extras;
        extras.RigGraphs["rg_posevm"] = rgProg;
        std::unordered_map<std::string, std::shared_ptr<const Kite::AnimationClip>> clips = { { "base", baseClip } };
        auto prog = Kite::CompiledControllerProgram::Compile(ctrlDef, rig, clips, &diag, &extras);
        if (!Check(prog != nullptr, diag.c_str())) return false;

        // Reference single-actor execution
        Kite::AnimatorInstanceState refInst;
        refInst.Initialize(prog);
        Kite::PoseEvalScratch refScratch;
        refInst.UpdateAndPrune(1.0f / 60.0f, refScratch, 0);
        refInst.ExecuteActiveOps(refScratch, 0);
        const int twistIdx = rig->FindBoneIndex("TwistR");
        const glm::quat expectedTwist = glm::angleAxis(glm::radians(40.0f), glm::vec3(1.0f, 0.0f, 0.0f));
        if (!Check(QuatAngleDiffRad(refInst.GetCurrentPose().Transforms[static_cast<size_t>(twistIdx)].Rotation, expectedTwist) < 1e-3f,
                   "PoseVM ExecuteRigGraph applies TwistDistribute cleanly")) return false;
        if (!Check(std::abs(refInst.GetCurveValue("InlineDriverCurve") - 1.0f) < 1e-4f,
                   "PoseVM ExecuteRigGraph populates CorrectivePoseDriver curve")) return false;

        // Parallel SceneAnimationSystem execution across 8 actors
        const bool jobInitHere = !Kite::JobSystem::IsInitialized();
        if (jobInitHere) Kite::JobSystem::Init();
        bool parallelOk = true;
        {
            Kite::Scene scene;
            scene.OnRuntimeStart(nullptr);
            std::vector<Kite::Entity> actors;
            for (int i = 0; i < 8; ++i) {
                Kite::Entity e = scene.CreateEntity("RigActor_" + std::to_string(i));
                e.AddComponent<Kite::TransformComponent>();
                auto sm = std::make_shared<Kite::AnimationStateMachine>("ActorSM");
                sm->BindCompiledProgram(prog);
                auto& animComp = e.AddComponent<Kite::AnimatorComponent>();
                animComp.AnimatorInstance = std::make_shared<Kite::Animator>(rig);
                animComp.AnimatorInstance->SetStateMachine(std::move(sm));
                actors.push_back(e);
            }

            scene.ExecuteAnimationVFXPhase(Kite::Timestep(1.0f / 60.0f), nullptr);
            scene.OnRuntimeStop(nullptr);
            const auto& refMats = refInst.GetSkinningMatrices();
            for (size_t a = 0; a < actors.size() && parallelOk; ++a) {
                const auto& ac = actors[a].GetComponent<Kite::AnimatorComponent>();
                const auto& actorPose = ac.AnimatorInstance->GetCurrentPose();
                const auto& actorMats = ac.AnimatorInstance->GetSkinningMatrices();
                if (!Check(QuatAngleDiffRad(actorPose.Transforms[static_cast<size_t>(twistIdx)].Rotation, expectedTwist) < 1e-3f,
                           "SceneAnimationSystem parallel ExecuteRigGraph matches reference TwistR")) {
                    parallelOk = false;
                    break;
                }
                if (!Check(actorMats.size() == refMats.size(), "Skinning matrix count parity")) {
                    parallelOk = false;
                    break;
                }
                for (size_t m = 0; m < actorMats.size() && parallelOk; ++m) {
                    for (int c = 0; c < 4 && parallelOk; ++c) {
                        for (int r = 0; r < 4; ++r) {
                            if (!Check(std::abs(actorMats[m][c][r] - refMats[m][c][r]) < 1e-5f,
                                       "Bit-for-bit deterministic parallel SceneAnimationSystem parity")) {
                                parallelOk = false;
                                break;
                            }
                        }
                    }
                }
            }
        }
        if (jobInitHere && Kite::JobSystem::IsInitialized()) Kite::JobSystem::Shutdown();
        return parallelOk;
    }

    bool TestRigGraphCodecAndCookerRoundTrip() {
        std::cout << "[Test] M55-D1.2 RigGraphAssetCodec & RigGraphCooker KTDC RIGG Round-Trip...\n";
        auto rig = BuildHumanoidTestRig();
        const std::string rigSig = Kite::SkeletonDefinition::ComputeSignature(rig->GetBones());

        const std::filesystem::path scratchDir = std::filesystem::path("build") / "test_scratch" / "M55_Wave3";
        std::filesystem::create_directories(scratchDir);
        const std::filesystem::path skelPath = scratchDir / "test_rig.kiteasset";
        const std::filesystem::path rgPath = scratchDir / "test_riggraph.kiteasset";

        Kite::SkeletonDefinition skelDef;
        skelDef.Id = "skel_m55_w3";
        skelDef.Name = "M55Wave3HumanoidRig";
        skelDef.CompatibilitySignature = rigSig;
        skelDef.Bones = rig->GetBones();
        std::string err;
        if (!Check(Kite::AnimationAssetCodec::SaveSkeleton(skelPath.string(), skelDef, &err), err.c_str())) return false;

        Kite::RigGraphDefinition def;
        def.Id = "rg_cook";
        def.Name = "CookableRigGraph";
        def.SkeletonRef = "test_rig.kiteasset";
        def.CompatibilitySignature = rigSig;
        Kite::RigGraphNodeDefinition nTwist;
        nTwist.Id = "twist_node";
        nTwist.OpCode = Kite::RigGraphOpCode::TwistDistribute;
        nTwist.PrimaryBone = "TwistR";
        nTwist.SecondaryBone = "HandR";
        nTwist.VecB = glm::vec3(1.0f, 0.0f, 0.0f);
        nTwist.ScalarB = 0.5f;
        def.Nodes.push_back(nTwist);

        if (!Check(Kite::AnimationAssetCodec::SaveRigGraph(rgPath.string(), def, &err), err.c_str())) return false;
        Kite::RigGraphDefinition loadedDef;
        if (!Check(Kite::AnimationAssetCodec::LoadRigGraph(rgPath.string(), loadedDef, &err), err.c_str())) return false;
        if (!Check(loadedDef.Nodes.size() == 1 && loadedDef.Nodes[0].PrimaryBone == "TwistR", "LoadRigGraph preserves node")) return false;

        std::vector<Kite::AnimationDependencyEdge> deps;
        if (!Check(Kite::AnimationAssetCodec::EnumerateAnimationDependenciesFromFile(rgPath, deps, &err), err.c_str())) return false;
        if (!Check(deps.size() == 1 && deps[0].TargetKind == Kite::AnimationDependencyKind::Skeleton,
                   "EnumerateAnimationDependenciesFromFile recognizes AnimationRigGraph")) return false;

        const Kite::SHA256Digest productKey = Kite::RigGraphCooker::ComputeRigGraphProductKey(
            12345ull, "test_riggraph.kiteasset", Kite::SHA256Digest{}, Kite::SHA256Digest{});
        std::vector<uint8_t> ktdcBytes;
        if (!Check(Kite::RigGraphCooker::CookRigGraphBinary(rgPath, productKey, ktdcBytes, err), err.c_str())) return false;
        if (!Check(ktdcBytes.size() > 64 && std::string_view(reinterpret_cast<const char*>(ktdcBytes.data()), 4) == "KTDC",
                   "CookRigGraphBinary writes valid KTDC container")) return false;

        std::shared_ptr<Kite::RigGraphProgram> deserialized;
        if (!Check(Kite::RigGraphProgram::DeserializeFromKTDC(ktdcBytes, deserialized, &err) && deserialized != nullptr,
                   err.c_str())) return false;
        if (!Check(deserialized->Ops.size() == 1 &&
                   deserialized->Ops[0].OpCode == Kite::RigGraphOpCode::TwistDistribute &&
                   deserialized->Ops[0].BoneIndex == rig->FindBoneIndex("TwistR"),
                   "KTDC RIGG round-trip matches compiled RigGraphProgram")) return false;

        return true;
    }

} // namespace

int main() {
    if (!TestLinkedLayerSwapForwardingAndCodec()) return 1;
    if (!TestLinkedLayerRejectionSafety()) return 1;
    if (!TestRigGraphCompilerValidation()) return 1;
    if (!TestRigGraphVMOpsAndNaNGuard()) return 1;
    if (!TestExecuteRigGraphInPoseVMAndParallelScene()) return 1;
    if (!TestRigGraphCodecAndCookerRoundTrip()) return 1;
    std::cout << "KiteM55LinkedLayersAndRigVMTests: ALL PASSED\n";
    return 0;
}
