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
#include <Kite/AnimationComponents.hpp>
#include <Kite/SceneAnimationSystem.hpp>
#include <Kite/Skeleton.hpp>
#include <Kite/AnimationClip.hpp>
#include <Kite/AnimationDefinition.hpp>
#include <Kite/AnimationAssetCodec.hpp>
#include <Kite/AnimationStateMachine.hpp>
#include <Kite/CompiledControllerProgram.hpp>
#include <Kite/Animator.hpp>
#include <Kite/PoseEvalContext.hpp>
#include <Kite/JobSystem.hpp>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iostream>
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

    std::shared_ptr<Kite::Skeleton> BuildTestRig() {
        auto rig = std::make_shared<Kite::Skeleton>("M55TestRig");
        const int root = rig->AddBone(MakeBone("Root", -1, glm::vec3(0.0f)));
        const int pelvis = rig->AddBone(MakeBone("Hips", root, glm::vec3(0.0f, 0.9f, 0.0f)));
        const int spine = rig->AddBone(MakeBone("Spine", pelvis, glm::vec3(0.0f, 0.25f, 0.0f)));
        const int neck = rig->AddBone(MakeBone("Neck", spine, glm::vec3(0.0f, 0.25f, 0.0f)));
        rig->AddBone(MakeBone("Head", neck, glm::vec3(0.0f, 0.2f, 0.0f)));

        const int upperArm = rig->AddBone(MakeBone("UpperArm_R", spine, glm::vec3(0.25f, 0.15f, 0.0f)));
        const int forearm = rig->AddBone(MakeBone("Forearm_R", upperArm, glm::vec3(0.0f, -0.28f, -0.02f)));
        rig->AddBone(MakeBone("Hand_R", forearm, glm::vec3(0.0f, -0.26f, 0.02f)));

        const int hipL = rig->AddBone(MakeBone("Hip_L", pelvis, glm::vec3(-0.1f, -0.05f, 0.0f)));
        const int kneeL = rig->AddBone(MakeBone("Knee_L", hipL, glm::vec3(0.0f, -0.42f, 0.02f)));
        rig->AddBone(MakeBone("Ankle_L", kneeL, glm::vec3(0.0f, -0.42f, -0.02f)));

        const int tail0 = rig->AddBone(MakeBone("Tail0", pelvis, glm::vec3(0.0f, 0.0f, -0.15f)));
        const int tail1 = rig->AddBone(MakeBone("Tail1", tail0, glm::vec3(0.0f, 0.0f, -0.22f)));
        rig->AddBone(MakeBone("TailTip", tail1, glm::vec3(0.0f, 0.0f, -0.22f)));

        const int hair0 = rig->AddBone(MakeBone("Hair0", neck, glm::vec3(0.0f, 0.12f, -0.1f)));
        rig->AddBone(MakeBone("HairTip", hair0, glm::vec3(0.0f, -0.02f, -0.24f)));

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
        return rig;
    }

    std::shared_ptr<Kite::AnimationClip> BuildOffsetClip(const Kite::Skeleton& rig,
                                                         const std::string& name,
                                                         const std::string& targetBone,
                                                         const glm::vec3& translationOffset,
                                                         const glm::quat& rotOffset = glm::quat(1.0f, 0.0f, 0.0f, 0.0f),
                                                         const std::string& curveName = "",
                                                         float curveValue = 0.0f) {
        auto clip = std::make_shared<Kite::AnimationClip>(name, 1.0f, 30.0f);
        for (size_t i = 0; i < rig.GetBoneCount(); ++i) {
            const auto* b = rig.GetBone(static_cast<int>(i));
            Kite::AnimationChannel ch;
            ch.BoneName = b->Name;
            const glm::vec3 pos = b->BindTranslation + ((b->Name == targetBone) ? translationOffset : glm::vec3(0.0f));
            const glm::quat rot = (b->Name == targetBone)
                ? glm::normalize(rotOffset * b->BindRotation)
                : b->BindRotation;
            ch.Positions = { { 0.0f, pos }, { 1.0f, pos } };
            ch.Rotations = { { 0.0f, rot }, { 1.0f, rot } };
            ch.Scales = { { 0.0f, b->BindScale }, { 1.0f, b->BindScale } };
            clip->AddChannel(ch);
        }
        if (!curveName.empty()) {
            Kite::AnimationFloatCurve curve;
            curve.Id = Kite::GenerateAnimationId();
            curve.Name = curveName;
            curve.Keys = { { 0.0f, curveValue }, { 1.0f, curveValue } };
            clip->SetCurves({ curve });
        }
        return clip;
    }

    Kite::AnimatorControllerDefinition MakeBaseController(const Kite::Skeleton& rig,
                                                          const std::string& baseClipRef) {
        Kite::AnimatorControllerDefinition def;
        def.Id = Kite::GenerateAnimationId();
        def.Name = "M55Ctrl";
        def.CompatibilitySignature = Kite::SkeletonDefinition::ComputeSignature(rig.GetBones());

        Kite::StateDefinition idle;
        idle.Id = Kite::GenerateAnimationId();
        idle.Name = "Idle";
        idle.NodeType = Kite::AnimationNodeType::Clip;
        idle.MotionAssetRef = baseClipRef;
        idle.Loop = true;
        def.EntryStateId = idle.Id;
        def.States.push_back(idle);
        return def;
    }

    Kite::PoseGraphNodeDefinition MakeNode(const std::string& id,
                                           const std::string& type,
                                           const std::string& targetRef = "",
                                           uint8_t maxLOD = 255) {
        Kite::PoseGraphNodeDefinition n;
        n.Id = id;
        n.Name = id;
        n.NodeType = type;
        n.TargetRef = targetRef;
        n.MaxLOD = maxLOD;
        return n;
    }

    Kite::PoseGraphLinkDefinition MakeLink(const std::string& id,
                                           const std::string& fromId,
                                           const std::string& toId,
                                           const std::string& pin = "Input") {
        Kite::PoseGraphLinkDefinition l;
        l.Id = id;
        l.FromNodeId = fromId;
        l.ToNodeId = toId;
        l.InputPin = pin;
        return l;
    }

    bool Test_SaveAndUseCachedPose() {
        std::cout << "[Test] M55-A1.2 SaveAndUseCachedPose...\n";
        bool ok = true;
        auto rig = BuildTestRig();
        const int handIdx = rig->FindBoneIndex("Hand_R");
        auto baseClip = BuildOffsetClip(*rig, "Base", "Hand_R", glm::vec3(0.0f, 0.25f, 0.0f));
        auto otherClip = BuildOffsetClip(*rig, "Other", "Hand_R", glm::vec3(0.0f, -0.25f, 0.0f));

        std::unordered_map<std::string, std::shared_ptr<const Kite::AnimationClip>> clips{
            { "clip://base", baseClip },
            { "clip://other", otherClip }
        };

        auto def = MakeBaseController(*rig, "clip://base");
        Kite::ParameterDefinition useCache;
        useCache.Id = "p_use";
        useCache.Name = "UseCache";
        useCache.Type = Kite::AnimatorParameterType::Bool;
        useCache.Default = true;
        def.Parameters.push_back(useCache);

        auto nSave = MakeNode("save", "SaveCachedPose");
        nSave.CacheName = "LocoCache";
        auto nUseA = MakeNode("useA", "UseCachedPose");
        nUseA.CacheName = "LocoCache";
        auto nUseB = MakeNode("useB", "UseCachedPose");
        nUseB.CacheName = "LocoCache";
        auto nSample = MakeNode("sampleOther", "SampleClip", "clip://other");
        auto nBranch = MakeNode("branch", "BlendByBool");
        nBranch.ParameterName = "UseCache";
        auto nBlend = MakeNode("overlay", "BlendOverride");
        nBlend.BlendTimeSeconds = 0.5f;
        auto nOut = MakeNode("out", "OutputPose");

        def.PoseGraphNodes = {
            MakeNode("base", "BasePose"),
            nSave, nSample, nUseA, nUseB, nBranch, nBlend, nOut
        };
        def.PoseGraphLinks = {
            MakeLink("l1", "base", "save", "Input"),
            MakeLink("l2", "save", "useA", "Input"),
            MakeLink("l3", "save", "useB", "Input"),
            MakeLink("l4", "sampleOther", "branch", "False"),
            MakeLink("l5", "useA", "branch", "True"),
            MakeLink("l6", "branch", "blend", "Input"), // fix pin below
            MakeLink("l7", "useB", "overlay", "Overlay"),
            MakeLink("l8", "overlay", "out", "Input")
        };
        // Fix link l6 destination to overlay Input.
        def.PoseGraphLinks[5].ToNodeId = "overlay";
        def.PoseGraphLinks[5].InputPin = "Input";

        std::string diag;
        auto prog = Kite::CompiledControllerProgram::Compile(def, rig, clips, &diag);
        ok &= Check(prog != nullptr, diag.c_str());
        if (!prog) return false;

        Kite::AnimatorInstanceState inst;
        inst.Initialize(prog);
        inst.SetBool("UseCache", true);
        Kite::PoseEvalScratch scratch;
        inst.UpdateAndPrune(0.016f, scratch, 0);
        inst.ExecuteActiveOps(scratch);

        const float yCached = inst.GetCurrentPose().Transforms[static_cast<size_t>(handIdx)].Translation.y;
        const float expectedY = rig->GetBone(handIdx)->BindTranslation.y + 0.25f;
        ok &= Check(std::abs(yCached - expectedY) < 1e-4f, "Cached pose consumed twice matches originalHandY");

        inst.SetBool("UseCache", false);
        inst.UpdateAndPrune(0.016f, scratch, 0);
        inst.ExecuteActiveOps(scratch);
        const float yBlended = inst.GetCurrentPose().Transforms[static_cast<size_t>(handIdx)].Translation.y;
        const float expectedBlended = rig->GetBone(handIdx)->BindTranslation.y; // lerp(-0.25, +0.25, 0.5) == 0
        ok &= Check(std::abs(yBlended - expectedBlended) < 1e-4f, "Branch false blends Other with UseCachedPose B");
        return ok;
    }

    bool Test_BlendByBoolAndBranchPruning() {
        std::cout << "[Test] M55-A1.2 BlendByBoolAndBranchPruning...\n";
        bool ok = true;
        auto rig = BuildTestRig();
        const int handIdx = rig->FindBoneIndex("Hand_R");
        auto clipA = BuildOffsetClip(*rig, "Idle", "Hand_R", glm::vec3(0.0f, 0.0f, 0.0f));
        auto clipB = BuildOffsetClip(*rig, "Attack", "Hand_R", glm::vec3(0.0f, 0.40f, 0.0f));

        std::unordered_map<std::string, std::shared_ptr<const Kite::AnimationClip>> clips{
            { "clip://idle", clipA },
            { "clip://attack", clipB }
        };

        auto def = MakeBaseController(*rig, "clip://idle");
        Kite::ParameterDefinition atk;
        atk.Id = "p_atk";
        atk.Name = "IsAttacking";
        atk.Type = Kite::AnimatorParameterType::Bool;
        atk.Default = false;
        def.Parameters.push_back(atk);

        auto nSample = MakeNode("sampleAtk", "SampleClip", "clip://attack");
        auto nBranch = MakeNode("br", "BlendByBool");
        nBranch.ParameterName = "IsAttacking";
        def.PoseGraphNodes = {
            MakeNode("base", "BasePose"),
            nSample,
            nBranch,
            MakeNode("out", "OutputPose")
        };
        def.PoseGraphLinks = {
            MakeLink("l1", "base", "br", "False"),
            MakeLink("l2", "sampleAtk", "br", "True"),
            MakeLink("l3", "br", "out", "Input")
        };

        std::string diag;
        auto prog = Kite::CompiledControllerProgram::Compile(def, rig, clips, &diag);
        ok &= Check(prog != nullptr, diag.c_str());
        if (!prog) return false;

        Kite::AnimatorInstanceState inst;
        inst.Initialize(prog);
        Kite::PoseEvalScratch scratch;

        inst.SetBool("IsAttacking", false);
        inst.UpdateAndPrune(0.016f, scratch, 0);
        inst.ExecuteActiveOps(scratch);
        ok &= Check(inst.GetLastPrunedOpCount() > 0u, "Inactive True SampleClip op is pruned when IsAttacking=false");
        const float yIdle = inst.GetCurrentPose().Transforms[static_cast<size_t>(handIdx)].Translation.y;
        ok &= Check(std::abs(yIdle - rig->GetBone(handIdx)->BindTranslation.y) < 1e-4f, "IsAttacking=false selects False pose");

        inst.SetBool("IsAttacking", true);
        inst.UpdateAndPrune(0.016f, scratch, 0);
        inst.ExecuteActiveOps(scratch);
        const float yAtk = inst.GetCurrentPose().Transforms[static_cast<size_t>(handIdx)].Translation.y;
        ok &= Check(std::abs(yAtk - (rig->GetBone(handIdx)->BindTranslation.y + 0.40f)) < 1e-4f,
                    "IsAttacking=true selects True SampleClip pose");
        return ok;
    }

    bool Test_BlendByIntAndSelectPoseByEnum() {
        std::cout << "[Test] M55-A1.2 BlendByIntAndSelectPoseByEnum...\n";
        bool ok = true;
        auto rig = BuildTestRig();
        const int headIdx = rig->FindBoneIndex("Head");
        auto c0 = BuildOffsetClip(*rig, "Stance0", "Head", glm::vec3(0.0f, 0.1f, 0.0f));
        auto c1 = BuildOffsetClip(*rig, "Stance1", "Head", glm::vec3(0.0f, 0.3f, 0.0f));
        auto c2 = BuildOffsetClip(*rig, "Stance2", "Head", glm::vec3(0.0f, 0.6f, 0.0f));

        std::unordered_map<std::string, std::shared_ptr<const Kite::AnimationClip>> clips{
            { "clip://s0", c0 }, { "clip://s1", c1 }, { "clip://s2", c2 }
        };

        auto def = MakeBaseController(*rig, "clip://s0");
        Kite::ParameterDefinition stance;
        stance.Id = "p_stance";
        stance.Name = "Stance";
        stance.Type = Kite::AnimatorParameterType::Int;
        stance.Default = 0;
        def.Parameters.push_back(stance);

        auto nSel = MakeNode("sel", "SelectPoseByEnum");
        nSel.ParameterName = "Stance";
        def.PoseGraphNodes = {
            MakeNode("s0", "SampleClip", "clip://s0"),
            MakeNode("s1", "SampleClip", "clip://s1"),
            MakeNode("s2", "SampleClip", "clip://s2"),
            nSel,
            MakeNode("out", "OutputPose")
        };
        def.PoseGraphLinks = {
            MakeLink("l0", "s0", "sel", "Case0"),
            MakeLink("l1", "s1", "sel", "Case1"),
            MakeLink("l2", "s2", "sel", "Case2"),
            MakeLink("l3", "sel", "out", "Input")
        };

        std::string diag;
        auto prog = Kite::CompiledControllerProgram::Compile(def, rig, clips, &diag);
        ok &= Check(prog != nullptr, diag.c_str());
        if (!prog) return false;

        Kite::AnimatorInstanceState inst;
        inst.Initialize(prog);
        Kite::PoseEvalScratch scratch;
        const float baseHeadY = rig->GetBone(headIdx)->BindTranslation.y;

        inst.SetInt("Stance", 2);
        inst.UpdateAndPrune(0.016f, scratch, 0);
        inst.ExecuteActiveOps(scratch);
        ok &= Check(inst.GetLastPrunedOpCount() >= 2u, "SelectPoseByEnum prunes 2 unselected SampleClip producers");
        ok &= Check(std::abs(inst.GetCurrentPose().Transforms[static_cast<size_t>(headIdx)].Translation.y - (baseHeadY + 0.6f)) < 1e-4f,
                    "SelectPoseByEnum chooses Case2");

        // Out-of-range integer falls back safely to Case0.
        inst.SetInt("Stance", 99);
        inst.UpdateAndPrune(0.016f, scratch, 0);
        inst.ExecuteActiveOps(scratch);
        ok &= Check(std::abs(inst.GetCurrentPose().Transforms[static_cast<size_t>(headIdx)].Translation.y - (baseHeadY + 0.1f)) < 1e-4f,
                    "Out-of-range enum falls back safely to Case0");
        return ok;
    }

    bool Test_DownwardMaxLODPruning() {
        std::cout << "[Test] M55-A1.2 DownwardMaxLODPruning...\n";
        bool ok = true;
        auto rig = BuildTestRig();
        const int handIdx = rig->FindBoneIndex("Hand_R");
        auto baseClip = BuildOffsetClip(*rig, "Base", "Hand_R", glm::vec3(0.0f));
        auto recoilClip = BuildOffsetClip(*rig, "Recoil", "Hand_R", glm::vec3(0.0f, 0.5f, 0.0f));
        std::unordered_map<std::string, std::shared_ptr<const Kite::AnimationClip>> clips{
            { "clip://base", baseClip },
            { "clip://recoil", recoilClip }
        };

        auto def = MakeBaseController(*rig, "clip://base");
        // Producer SampleClip has MaxLOD=255, consumer BlendAdditive has MaxLOD=0 -> downward propagation clamps producer to 0.
        auto nSampleRecoil = MakeNode("sampleRecoil", "SampleClip", "clip://recoil", 255);
        auto nAdd = MakeNode("addRecoil", "BlendAdditive", "", 0);
        def.PoseGraphNodes = {
            MakeNode("base", "BasePose", "", 255),
            nSampleRecoil,
            nAdd,
            MakeNode("out", "OutputPose", "", 255)
        };
        def.PoseGraphLinks = {
            MakeLink("l1", "base", "addRecoil", "Input"),
            MakeLink("l2", "sampleRecoil", "addRecoil", "Overlay"),
            MakeLink("l3", "addRecoil", "out", "Input")
        };

        std::string diag;
        auto prog = Kite::CompiledControllerProgram::Compile(def, rig, clips, &diag);
        ok &= Check(prog != nullptr, diag.c_str());
        if (!prog) return false;

        Kite::AnimatorInstanceState inst;
        inst.Initialize(prog);
        Kite::PoseEvalScratch scratch;

        inst.UpdateAndPrune(0.016f, scratch, 0);
        inst.ExecuteActiveOps(scratch);
        const uint32_t lod0Active = inst.GetLastActiveOpCount();
        const float yLod0 = inst.GetCurrentPose().Transforms[static_cast<size_t>(handIdx)].Translation.y;
        ok &= Check(std::abs(yLod0 - (rig->GetBone(handIdx)->BindTranslation.y + 0.5f)) < 1e-4f,
                    "LOD0 applies BlendAdditive recoil");

        inst.UpdateAndPrune(0.016f, scratch, 1);
        inst.ExecuteActiveOps(scratch);
        const uint32_t lod1Active = inst.GetLastActiveOpCount();
        const float yLod1 = inst.GetCurrentPose().Transforms[static_cast<size_t>(handIdx)].Translation.y;
        ok &= Check(lod1Active + 2u <= lod0Active, "LOD1 prunes both LOD-0 BlendAdditive and propagated upstream SampleClip");
        ok &= Check(std::abs(yLod1 - rig->GetBone(handIdx)->BindTranslation.y) < 1e-4f,
                    "LOD1 passes base pose cleanly through skipped additive node");
        return ok;
    }

    bool Test_CyclicPoseGraphRejected() {
        std::cout << "[Test] M55-A1.2 CyclicPoseGraphRejected...\n";
        bool ok = true;
        auto rig = BuildTestRig();
        auto baseClip = BuildOffsetClip(*rig, "Base", "Hand_R", glm::vec3(0.0f));
        std::unordered_map<std::string, std::shared_ptr<const Kite::AnimationClip>> clips{
            { "clip://base", baseClip }
        };

        auto def = MakeBaseController(*rig, "clip://base");
        auto nA = MakeNode("a", "SaveCachedPose");
        nA.CacheName = "CA";
        auto nB = MakeNode("b", "SaveCachedPose");
        nB.CacheName = "CB";
        def.PoseGraphNodes = { nA, nB };
        def.PoseGraphLinks = {
            MakeLink("l1", "a", "b", "Input"),
            MakeLink("l2", "b", "a", "Input")
        };

        std::string diag;
        auto prog = Kite::CompiledControllerProgram::Compile(def, rig, clips, &diag);
        ok &= Check(prog == nullptr && diag.find("cycle") != std::string::npos,
                    "Cyclic PoseGraph fails compile deterministically with cycle diagnostic");
        return ok;
    }

    bool Test_InlineProceduralOrdering_AndAllSixOps() {
        std::cout << "[Test] M55-A1.2 InlineProceduralOrdering_AndAllSixOps...\n";
        bool ok = true;
        auto rig = BuildTestRig();
        const int handIdx = rig->FindBoneIndex("Hand_R");
        const int ankleIdx = rig->FindBoneIndex("Ankle_L");
        const int headIdx = rig->FindBoneIndex("Head");
        const int tailTipIdx = rig->FindBoneIndex("TailTip");
        const int hairTipIdx = rig->FindBoneIndex("HairTip");

        auto baseClip = BuildOffsetClip(*rig, "Base", "Spine", glm::vec3(0.0f), glm::quat(1, 0, 0, 0), "FootLock_L", 1.0f);
        auto recoilClip = BuildOffsetClip(*rig, "Recoil", "Hand_R", glm::vec3(0.0f, 0.08f, -0.05f));
        std::unordered_map<std::string, std::shared_ptr<const Kite::AnimationClip>> clips{
            { "clip://base", baseClip },
            { "clip://recoil", recoilClip }
        };

        // 1. HandIK BEFORE BlendAdditive recoil: final hand position must include BOTH HandIK reach AND recoil offset.
        {
            auto def = MakeBaseController(*rig, "clip://base");
            def.PoseGraphNodes = {
                MakeNode("base", "BasePose"),
                MakeNode("handIK", "ApplyHandIK"),
                MakeNode("recoilSample", "SampleClip", "clip://recoil"),
                MakeNode("recoilAdd", "BlendAdditive"),
                MakeNode("out", "OutputPose")
            };
            def.PoseGraphLinks = {
                MakeLink("l1", "base", "handIK", "Input"),
                MakeLink("l2", "handIK", "recoilAdd", "Input"),
                MakeLink("l3", "recoilSample", "recoilAdd", "Overlay"),
                MakeLink("l4", "recoilAdd", "out", "Input")
            };

            std::string diag;
            auto prog = Kite::CompiledControllerProgram::Compile(def, rig, clips, &diag);
            ok &= Check(prog != nullptr && prog->HasInlineProceduralStage(Kite::InlineProc_HandIK),
                        "Compiled program exposes InlineProc_HandIK bit");
            if (!prog) return false;

            std::vector<Kite::HandIKChainConfig> handChains = {
                { "RightArm", "UpperArm_R", "Forearm_R", "Hand_R", glm::vec3(0, 0, -1), 0.995f, 0.0f, 1.0f, 0.0f }
            };
            std::vector<Kite::HandIKTargetInput> handTargets(1);
            handTargets[0].Active = true;
            handTargets[0].TargetActorLocalPos = glm::vec3(0.28f, 1.15f, 0.28f);
            Kite::HandIKRuntimeState handState;

            Kite::PoseEvalContext ctx;
            ctx.FixedDt = 1.0f / 60.0f;
            ctx.HandIKChains = handChains;
            ctx.HandIKTargets = handTargets;
            ctx.HandIKState = &handState;

            Kite::AnimatorInstanceState inst;
            inst.Initialize(prog);
            Kite::PoseEvalScratch scratch;
            inst.UpdateAndPrune(ctx.FixedDt, scratch, 0);
            inst.ExecuteActiveOps(scratch, 0, nullptr, &ctx);

            const glm::vec3 withRecoilPos = glm::vec3(inst.GetGlobalMatrices()[static_cast<size_t>(handIdx)][3]);

            // Compare against HandIK alone (BlendAdditive weight = 0): recoil shifts hand by roughly (0, +0.08, -0.05) in forearm frame.
            const float deltaLen = glm::length(withRecoilPos - handTargets[0].TargetActorLocalPos);
            ok &= Check(deltaLen > 0.05f && deltaLen < 0.25f,
                        "HandIK followed by BlendAdditiveRecoil produces combined target + recoil delta");
        }

        // 2. Verify all 6 procedural ops execute via PoseEvalContext in a single linear PoseGraph.
        {
            auto def = MakeBaseController(*rig, "clip://base");
            def.PoseGraphNodes = {
                MakeNode("warp", "ApplyLocomotionWarping"),
                MakeNode("foot", "ApplyFootIK"),
                MakeNode("look", "ApplyLookAtIK"),
                MakeNode("hand", "ApplyHandIK"),
                MakeNode("chain", "ApplyChainIK"),
                MakeNode("spring", "ApplySpringBones")
            };
            std::string diag;
            auto prog = Kite::CompiledControllerProgram::Compile(def, rig, clips, &diag);
            ok &= Check(prog != nullptr &&
                        prog->HasInlineProceduralStage(Kite::InlineProc_LocomotionWarping) &&
                        prog->HasInlineProceduralStage(Kite::InlineProc_FootIK) &&
                        prog->HasInlineProceduralStage(Kite::InlineProc_LookAtIK) &&
                        prog->HasInlineProceduralStage(Kite::InlineProc_HandIK) &&
                        prog->HasInlineProceduralStage(Kite::InlineProc_ChainIK) &&
                        prog->HasInlineProceduralStage(Kite::InlineProc_SpringBones),
                        "All 6 inline procedural mask bits set on CompiledControllerProgram");
            if (!prog) return false;

            Kite::LocomotionWarpingConfig lwCfg;
            lwCfg.Feet = { { "L", "Hip_L", "Knee_L", "Ankle_L", "FootLock_L", glm::vec3(0, 0, 1), 0.995f, 1.0f } };
            Kite::LocomotionWarpingRuntimeState lwState;

            Kite::FootIKConfig footCfg;
            footCfg.PelvisBoneName = "Hips";
            footCfg.Feet = { { "f0", "L", "Hip_L", "Knee_L", "Ankle_L", glm::vec3(0, 0, 1), 0.08f, 0.45f, 1.1f, 0.0f, 0.87f, 1.0f } };
            Kite::FootIKRuntimeState footState;

            Kite::LookAtIKConfig lookCfg;
            lookCfg.SmoothSpeed = 0.0f;
            lookCfg.Bones = { { "Spine", 0.3f, 0.8f, 0.5f }, { "Head", 0.9f, 0.8f, 0.5f } };
            Kite::LookAtIKRuntimeState lookState;

            std::vector<Kite::HandIKChainConfig> handChains = {
                { "R", "UpperArm_R", "Forearm_R", "Hand_R", glm::vec3(0, 0, -1), 0.995f, 0.0f, 1.0f, 0.0f }
            };
            std::vector<Kite::HandIKTargetInput> handTargets(1);
            handTargets[0].Active = true;
            handTargets[0].TargetActorLocalPos = glm::vec3(0.30f, 1.1f, 0.25f);
            Kite::HandIKRuntimeState handState;

            std::vector<Kite::ChainIKConfig> chainCfgs = {
                { "Tail", "Tail0", "TailTip", 2u, Kite::ChainIKAlgorithm::FABRIK, 10u, 1e-3f, 1.0f, 0.0f, 1.5f }
            };
            std::vector<Kite::ChainIKTargetInput> chainTargets(1);
            chainTargets[0].Active = true;
            chainTargets[0].TargetActorLocalPos = glm::vec3(0.25f, 1.0f, -0.50f);
            Kite::ChainIKRuntimeState chainState;

            Kite::SpringBoneConfig sbCfg;
            sbCfg.Joints = { { "Hair0", "HairTip", glm::vec3(0, 1, 0), 0.24f, 10.0f, 4.0f, 1.0f, 2.0f, 1.2f, 0.02f, 1.0f } };
            Kite::SpringBoneRuntimeState sbState;

            Kite::PoseEvalContext ctx;
            ctx.FixedDt = 1.0f / 60.0f;
            ctx.ActorWorldPosD = glm::dvec3(0.0);
            ctx.ActorWorldMatrix = glm::mat4(1.0f);
            ctx.GroundVelocityWorld = glm::vec3(0.0f, 0.0f, 3.0f);
            ctx.LocomotionWarpConfig = &lwCfg;
            ctx.LocomotionWarpState = &lwState;
            ctx.FootIK = &footCfg;
            ctx.FootIKState = &footState;
            ctx.FootContactTraceFn = [](const Kite::TwoBoneIKChainConfig&, const glm::vec3& orig,
                                        const glm::vec3&, float, Kite::FootContactSample& out) {
                out.HasHit = true;
                out.ContactWorldPoint = glm::vec3(orig.x, 0.12f, orig.z);
                out.ContactWorldNormal = glm::vec3(0.0f, 1.0f, 0.0f);
                return true;
            };
            ctx.LookAtIK = &lookCfg;
            ctx.LookAtIKState = &lookState;
            ctx.LookAtTargetActive = true;
            ctx.LookAtTargetLocal = glm::vec3(1.5f, 1.7f, 1.5f);
            ctx.HandIKChains = handChains;
            ctx.HandIKTargets = handTargets;
            ctx.HandIKState = &handState;
            ctx.ChainIKChains = chainCfgs;
            ctx.ChainIKTargets = chainTargets;
            ctx.ChainIKState = &chainState;
            ctx.SpringBone = &sbCfg;
            ctx.SpringBoneState = &sbState;
            ctx.WindSampleFn = [](const glm::dvec3&) { return glm::vec3(10.0f, 0.0f, 0.0f); };

            Kite::AnimatorInstanceState inst;
            inst.Initialize(prog);
            Kite::PoseEvalScratch scratch;
            for (int tick = 0; tick < 8; ++tick) {
                inst.UpdateAndPrune(ctx.FixedDt, scratch, 0);
                inst.ExecuteActiveOps(scratch, 0, nullptr, &ctx);
            }

            ok &= Check(inst.GetGlobalMatrices()[static_cast<size_t>(ankleIdx)][3].y > 0.05f,
                        "Inline FootIK adjusted ankle above bind height");
            ok &= Check(std::abs(inst.GetCurrentPose().Transforms[static_cast<size_t>(headIdx)].Rotation.y) > 0.05f,
                        "Inline LookAtIK turned head toward target");
            ok &= Check(glm::length(glm::vec3(inst.GetGlobalMatrices()[static_cast<size_t>(handIdx)][3]) -
                                    handTargets[0].TargetActorLocalPos) < 0.05f,
                        "Inline HandIK reached target");
            ok &= Check(glm::length(glm::vec3(inst.GetGlobalMatrices()[static_cast<size_t>(tailTipIdx)][3]) -
                                    chainTargets[0].TargetActorLocalPos) < 0.12f,
                        "Inline ChainIK moved tail tip toward target");
            ok &= Check(inst.GetGlobalMatrices()[static_cast<size_t>(hairTipIdx)][3].x > 0.01f,
                        "Inline SpringBones deflected hair tip under wind callback");
        }
        return ok;
    }

    bool Test_SceneAnimationSystem_InlineVsM38ParityAndParallelIsolation() {
        std::cout << "[Test] M55-A1.2 SceneAnimationSystem Inline vs M38 Parity & Parallel Isolation...\n";
        bool ok = true;
        const bool initHere = !Kite::JobSystem::IsInitialized();
        if (initHere) {
            Kite::JobSystem::Init();
        }

        auto rig = BuildTestRig();
        auto clip = BuildOffsetClip(*rig, "Idle", "Spine", glm::vec3(0.0f));
        std::unordered_map<std::string, std::shared_ptr<const Kite::AnimationClip>> clips{
            { "clip://idle", clip }
        };

        auto makeAnimator = [&](bool inlineProcedural) {
            auto def = MakeBaseController(*rig, "clip://idle");
            if (inlineProcedural) {
                def.PoseGraphNodes = {
                    MakeNode("lw", "ApplyLocomotionWarping"),
                    MakeNode("la", "ApplyLookAtIK"),
                    MakeNode("ha", "ApplyHandIK"),
                    MakeNode("ch", "ApplyChainIK"),
                    MakeNode("sp", "ApplySpringBones")
                };
            }
            auto prog = Kite::CompiledControllerProgram::Compile(def, rig, clips);
            auto sm = std::make_shared<Kite::AnimationStateMachine>("SM");
            sm->BindCompiledProgram(prog);
            auto anim = std::make_shared<Kite::Animator>(rig);
            anim->SetStateMachine(sm);
            return anim;
        };

        auto runCohort = [&](bool inlineProcedural, bool forceSerial, int count) -> std::vector<std::vector<glm::mat4>> {
            Kite::SceneAnimationSystem::SetForceSerialFootIKForTests(forceSerial);
            Kite::Scene scene;
            std::vector<Kite::Entity> actors;
            actors.reserve(static_cast<size_t>(count));

            for (int i = 0; i < count; ++i) {
                auto e = scene.CreateEntity("Actor_" + std::to_string(i));
                e.AddComponent<Kite::TransformComponent>().SetTranslationD(glm::dvec3(i * 2.5, 0.0, 0.0));
                auto& ac = e.AddComponent<Kite::AnimatorComponent>();
                ac.AnimatorInstance = makeAnimator(inlineProcedural);

                auto& lw = e.AddComponent<Kite::LocomotionWarpingComponent>();
                lw.UseExplicitVelocityOverride = true;
                lw.ExplicitGroundVelocityWorld = glm::vec3(0.0f, 0.0f, 2.5f);
                lw.Config.Feet = { { "L", "Hip_L", "Knee_L", "Ankle_L", "", glm::vec3(0, 0, 1), 0.995f, 1.0f } };

                auto& la = e.AddComponent<Kite::LookAtIKComponent>();
                la.Config.SmoothSpeed = 12.0f;
                la.Config.Bones = { { "Spine", 0.3f, 0.8f, 0.5f }, { "Head", 0.9f, 0.8f, 0.5f } };
                la.TargetWorldPositionD = glm::dvec3(i * 2.5 + 1.2, 1.6, 2.5);
                la.TargetActive = true;

                auto& hi = e.AddComponent<Kite::HandIKComponent>();
                hi.Chains = { { "R", "UpperArm_R", "Forearm_R", "Hand_R", glm::vec3(0, 0, -1), 0.995f, 15.0f, 1.0f, 0.0f } };
                hi.TargetWorldPositionsD = { glm::dvec3(i * 2.5 + 0.3, 1.1, 0.25) };
                hi.TargetActives = { 1 };

                auto& ci = e.AddComponent<Kite::ChainIKComponent>();
                ci.Chains = { { "Tail", "Tail0", "TailTip", 2u, Kite::ChainIKAlgorithm::FABRIK, 10u, 1e-3f, 0.9f, 15.0f, 1.5f } };
                ci.TargetWorldPositionsD = { glm::dvec3(i * 2.5 + 0.2, 0.9, -0.5) };
                ci.TargetActives = { 1 };

                auto& sb = e.AddComponent<Kite::SpringBoneComponent>();
                sb.Config.Joints = { { "Hair0", "HairTip", glm::vec3(0, 1, 0), 0.24f, 18.0f, 5.0f, 1.0f, 1.0f, 1.2f, 0.02f, 1.0f } };

                actors.push_back(e);
            }

            scene.OnRuntimeStart(nullptr);
            for (int t = 0; t < 5; ++t) {
                scene.ExecuteAnimationVFXPhase(Kite::Timestep(1.0f / 60.0f), nullptr);
            }
            std::vector<std::vector<glm::mat4>> result(actors.size());
            for (size_t i = 0; i < actors.size(); ++i) {
                result[i] = actors[i].GetComponent<Kite::AnimatorComponent>().AnimatorInstance->GetGlobalMatrices();
            }
            scene.OnRuntimeStop(nullptr);
            Kite::SceneAnimationSystem::SetForceSerialFootIKForTests(false);
            return result;
        };

        // Compare Inline Procedural PoseVM vs legacy M38 ECS post-eval (same actor order = exact parity, zero double-apply!).
        const auto m38Mats = runCohort(false, true, 4);
        const auto inlineMats = runCohort(true, true, 4);
        float maxDiff = 0.0f;
        for (size_t a = 0; a < m38Mats.size(); ++a) {
            for (size_t b = 0; b < m38Mats[a].size(); ++b) {
                for (int col = 0; col < 4; ++col) {
                    for (int row = 0; row < 4; ++row) {
                        maxDiff = std::max(maxDiff, std::abs(m38Mats[a][b][col][row] - inlineMats[a][b][col][row]));
                    }
                }
            }
        }
        ok &= Check(maxDiff < 1e-4f, "Inline PoseVM matches legacy M38 ECS post-eval (< 1e-4, zero double-application)");

        // 32-actor enkiTS parallel vs serial determinism.
        const auto parallel32 = runCohort(true, false, 32);
        const auto serial32 = runCohort(true, true, 32);
        for (size_t a = 0; a < 32; ++a) {
            ok &= Check(serial32[a].size() == parallel32[a].size() &&
                        std::memcmp(serial32[a].data(), parallel32[a].data(), serial32[a].size() * sizeof(glm::mat4)) == 0,
                        "32-actor enkiTS parallel inline PoseVM matches serial bit-for-bit");
        }

        if (initHere) {
            Kite::JobSystem::Shutdown();
        }
        return ok;
    }

    bool Test_AnimationAssetCodec_M55PoseGraphRoundTrip() {
        std::cout << "[Test] M55-A1.2 AnimationAssetCodec RoundTrip...\n";
        bool ok = true;
        auto rig = BuildTestRig();
        Kite::AnimatorControllerDefinition def = MakeBaseController(*rig, "clip://idle");

        Kite::ParameterDefinition pStance;
        pStance.Id = "p_stance";
        pStance.Name = "Stance";
        pStance.Type = Kite::AnimatorParameterType::Int;
        pStance.Default = 1;
        def.Parameters.push_back(pStance);

        Kite::PoseGraphNodeDefinition nSave = MakeNode("save", "SaveCachedPose");
        nSave.CacheName = "BaseCache";
        Kite::PoseGraphNodeDefinition nSel = MakeNode("sel", "SelectPoseByEnum");
        nSel.ParameterName = "Stance";
        nSel.BlendTimeSeconds = 0.25f;
        nSel.CaseRefs = { "clip://a", "clip://b", "BaseCache" };
        def.PoseGraphNodes = { MakeNode("base", "BasePose"), nSave, nSel, MakeNode("out", "OutputPose") };
        def.PoseGraphLinks = {
            MakeLink("l1", "base", "save", "Input"),
            MakeLink("l2", "save", "sel", "Case0"),
            MakeLink("l3", "sel", "out", "Input")
        };

        Kite::AssetDocument doc;
        ok &= Check(Kite::AnimationAssetCodec::EncodeAnimatorController(def, doc), "Encode M55 PoseGraph controller");
        Kite::AnimatorControllerDefinition decoded;
        std::string err;
        ok &= Check(Kite::AnimationAssetCodec::DecodeAnimatorController(doc, decoded, &err), err.c_str());
        ok &= Check(decoded.PoseGraphNodes.size() == def.PoseGraphNodes.size(), "Node count round-trips");
        if (decoded.PoseGraphNodes.size() == def.PoseGraphNodes.size()) {
            ok &= Check(decoded.PoseGraphNodes[1].CacheName == "BaseCache", "CacheName round-trips");
            ok &= Check(decoded.PoseGraphNodes[2].ParameterName == "Stance", "ParameterName round-trips");
            ok &= Check(std::abs(decoded.PoseGraphNodes[2].BlendTimeSeconds - 0.25f) < 1e-4f, "BlendTimeSeconds round-trips");
            ok &= Check(decoded.PoseGraphNodes[2].CaseRefs == def.PoseGraphNodes[2].CaseRefs, "CaseRefs round-trip");
        }
        return ok;
    }

} // namespace

int main() {
    bool allOk = true;
    allOk &= Test_SaveAndUseCachedPose();
    allOk &= Test_BlendByBoolAndBranchPruning();
    allOk &= Test_BlendByIntAndSelectPoseByEnum();
    allOk &= Test_DownwardMaxLODPruning();
    allOk &= Test_CyclicPoseGraphRejected();
    allOk &= Test_InlineProceduralOrdering_AndAllSixOps();
    allOk &= Test_SceneAnimationSystem_InlineVsM38ParityAndParallelIsolation();
    allOk &= Test_AnimationAssetCodec_M55PoseGraphRoundTrip();

    if (!allOk) {
        std::cerr << "KiteM55ComposablePoseVMTests: FAILED\n";
        return 1;
    }
    std::cout << "KiteM55ComposablePoseVMTests: ALL PASSED\n";
    return 0;
}
