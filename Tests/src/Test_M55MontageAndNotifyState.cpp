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
#include <Kite/PhysicsComponents.hpp>
#include <Kite/PhysicsScene.hpp>
#include <Kite/PhysicsEngine.hpp>
#include <Kite/ScriptComponents.hpp>
#include <Kite/ScriptableEntity.hpp>
#include <Kite/AnimationComponents.hpp>
#include <Kite/SceneAnimationSystem.hpp>
#include <Kite/Skeleton.hpp>
#include <Kite/AnimationClip.hpp>
#include <Kite/AnimationDefinition.hpp>
#include <Kite/AnimationAssetCodec.hpp>
#include <Kite/AnimationMontage.hpp>
#include <Kite/AnimationStateMachine.hpp>
#include <Kite/CompiledControllerProgram.hpp>
#include <Kite/Animator.hpp>
#include <Kite/MontageCooker.hpp>
#include <Kite/JobSystem.hpp>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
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

    std::shared_ptr<Kite::Skeleton> BuildMontageRig() {
        auto rig = std::make_shared<Kite::Skeleton>("M55MontageRig");
        const int root = rig->AddBone(MakeBone("Root", -1, glm::vec3(0.0f)));
        const int pelvis = rig->AddBone(MakeBone("Hips", root, glm::vec3(0.0f, 0.9f, 0.0f)));
        const int spine = rig->AddBone(MakeBone("Spine", pelvis, glm::vec3(0.0f, 0.25f, 0.0f)));
        rig->AddBone(MakeBone("Hand_R", spine, glm::vec3(0.3f, 0.2f, 0.2f)));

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

    std::shared_ptr<Kite::AnimationClip> BuildMontageClip(const Kite::Skeleton& rig,
                                                          const std::string& name,
                                                          float duration,
                                                          const glm::vec3& handOffset,
                                                          float rootDistZ = 0.0f) {
        auto clip = std::make_shared<Kite::AnimationClip>(name, duration, 60.0f);
        for (size_t i = 0; i < rig.GetBoneCount(); ++i) {
            const auto* b = rig.GetBone(static_cast<int>(i));
            Kite::AnimationChannel ch;
            ch.BoneName = b->Name;
            if (b->Name == "Root" && std::abs(rootDistZ) > 1e-5f) {
                ch.Positions = {
                    { 0.0f, glm::vec3(0.0f) },
                    { duration, glm::vec3(0.0f, 0.0f, rootDistZ) }
                };
            } else {
                const glm::vec3 p = b->BindTranslation + (b->Name == "Hand_R" ? handOffset : glm::vec3(0.0f));
                ch.Positions = { { 0.0f, p }, { duration, p } };
            }
            ch.Rotations = { { 0.0f, b->BindRotation }, { duration, b->BindRotation } };
            ch.Scales = { { 0.0f, b->BindScale }, { duration, b->BindScale } };
            clip->AddChannel(ch);
        }
        if (std::abs(rootDistZ) > 1e-5f) {
            Kite::RootMotionConfig rm;
            rm.Mode = Kite::RootMotionMode::RootBone;
            rm.LocomotionBone = "Root";
            rm.ExtractTranslationX = true;
            rm.ExtractTranslationZ = true;
            rm.ExtractYaw = true;
            clip->SetRootMotion(rm);
        }
        return clip;
    }

    std::shared_ptr<const Kite::CompiledControllerProgram> CompileSlotController(
        const std::shared_ptr<Kite::Skeleton>& rig,
        const std::shared_ptr<Kite::AnimationClip>& baseClip,
        const std::string& slotName,
        bool additiveSlot = false,
        const std::string& maskRef = "") {

        Kite::AnimatorControllerDefinition def;
        def.Id = Kite::GenerateAnimationId();
        def.Name = "MontageSlotCtrl";
        def.CompatibilitySignature = Kite::SkeletonDefinition::ComputeSignature(rig->GetBones());

        if (!maskRef.empty()) {
            Kite::AvatarMaskDefinition mask;
            mask.Id = "mask_upper";
            mask.Name = maskRef;
            mask.BoneWeights = {
                { "Root", 0.0f },
                { "Hips", 0.0f },
                { "Spine", 1.0f },
                { "Hand_R", 1.0f }
            };
            def.Masks.push_back(mask);
        }

        Kite::StateDefinition idle;
        idle.Id = Kite::GenerateAnimationId();
        idle.Name = "Idle";
        idle.NodeType = Kite::AnimationNodeType::Clip;
        idle.MotionAssetRef = "clip://idle";
        idle.Loop = true;
        def.EntryStateId = idle.Id;
        def.States.push_back(idle);

        Kite::PoseGraphNodeDefinition slotNode;
        slotNode.Id = "slot_node";
        slotNode.Name = "Slot_" + slotName;
        slotNode.NodeType = additiveSlot ? "EvaluateSlotAdditive" : "EvaluateSlot";
        slotNode.TargetRef = slotName;
        slotNode.ParameterName = maskRef;
        def.PoseGraphNodes.push_back(slotNode);

        std::unordered_map<std::string, std::shared_ptr<const Kite::AnimationClip>> clips{
            { "clip://idle", baseClip }
        };
        std::string diag;
        return Kite::CompiledControllerProgram::Compile(def, rig, clips, &diag);
    }

    bool TestMontageSectionChainingAndJump() {
        std::cout << "[Test] M55-C1.2 Montage Combo Section Chaining, Loop & Inertialized Jump...\n";
        bool ok = true;
        auto rig = BuildMontageRig();
        auto idleClip = BuildMontageClip(*rig, "Idle", 1.0f, glm::vec3(0.0f));
        auto comboClip = BuildMontageClip(*rig, "ComboClip", 1.5f, glm::vec3(0.0f, 0.5f, 0.0f));

        // 3 sections: Attack1 [0.0..0.4], ComboFollowup [0.4..0.8], Recover [0.8..1.2], LoopHold [1.2..1.5]
        Kite::AnimationMontageDefinition mDef;
        mDef.Id = "mnt_combo";
        mDef.Name = "SwordCombo";
        mDef.ClipRef = "clip://combo";
        mDef.SlotName = "UpperBody";
        mDef.BlendInSeconds = 0.0f;
        mDef.BlendOutSeconds = 0.0f;
        mDef.Sections = {
            { "s1", "Attack1", 0.0f, 0.4f, "Recover", false, Kite::TransitionBlendMode::Inertialize, 0.05f },
            { "s2", "ComboFollowup", 0.4f, 0.8f, "Recover", false, Kite::TransitionBlendMode::Inertialize, 0.05f },
            { "s3", "Recover", 0.8f, 1.2f, "", false, Kite::TransitionBlendMode::Inertialize, 0.05f },
            { "s4", "LoopHold", 1.2f, 1.5f, "", true, Kite::TransitionBlendMode::Crossfade, 0.05f }
        };
        std::shared_ptr<Kite::CompiledMontage> montage;
        std::string err;
        ok &= Check(Kite::CompiledMontage::BuildFromDefinition(mDef, *rig, comboClip, montage, &err) && montage != nullptr,
                    "CompiledMontage builds valid 4-section combo montage");
        if (!montage) return false;

        auto prog = CompileSlotController(rig, idleClip, "UpperBody");
        ok &= Check(prog != nullptr, "Slot controller compiled");
        if (!prog) return false;

        Kite::AnimatorInstanceState inst;
        inst.Initialize(prog);
        Kite::PoseEvalScratch scratch;

        const auto res = inst.MontagePlay(montage, "Attack1", 1.0f, 0.0f);
        ok &= Check(res.Status == Kite::ActionCommandStatus::Accepted && inst.IsMontageActive(res.PlaybackHandle),
                    "MontagePlay starts Attack1 cleanly");

        // Redirect Attack1 -> ComboFollowup live before 0.4s
        ok &= Check(inst.MontageSetNextSection(res.PlaybackHandle, "Attack1", "ComboFollowup"),
                    "MontageSetNextSection Attack1 -> ComboFollowup succeeds");

        for (int i = 0; i < 25; ++i) {
            inst.UpdateAndPrune(0.02f, scratch, 0);
            inst.ExecuteActiveOps(scratch, 0);
        }
        ok &= Check(inst.GetMontageCurrentSection(res.PlaybackHandle) == "ComboFollowup",
                    "Montage automatically chained into ComboFollowup at 0.50s");

        for (int i = 0; i < 20; ++i) {
            inst.UpdateAndPrune(0.02f, scratch, 0);
            inst.ExecuteActiveOps(scratch, 0);
        }
        ok &= Check(inst.GetMontageCurrentSection(res.PlaybackHandle) == "Recover",
                    "Montage chained into Recover at 0.90s");

        // Jump cleanly into LoopHold with inertialization
        ok &= Check(inst.MontageJumpToSection(res.PlaybackHandle, "LoopHold", true),
                    "MontageJumpToSection to LoopHold succeeds");
        for (int i = 0; i < 25; ++i) {
            inst.UpdateAndPrune(0.02f, scratch, 0);
            inst.ExecuteActiveOps(scratch, 0);
        }
        ok &= Check(inst.IsMontageActive(res.PlaybackHandle) &&
                    inst.GetMontageCurrentSection(res.PlaybackHandle) == "LoopHold",
                    "LoopHold section stays active past its 0.3s span via looping");

        inst.MontageStop(res.PlaybackHandle, 0.0f);
        ok &= Check(!inst.IsMontageActive(res.PlaybackHandle), "MontageStop(0) terminates immediately");
        return ok;
    }

    bool TestEvaluateSlotIdleAndBlending() {
        std::cout << "[Test] M55-C1.2 EvaluateSlot Idle Pass-Through, Override/Additive & Priority...\n";
        bool ok = true;
        auto rig = BuildMontageRig();
        const int handIdx = rig->FindBoneIndex("Hand_R");
        const glm::vec3 baseHandBind = rig->GetBone(handIdx)->BindTranslation;

        auto idleClip = BuildMontageClip(*rig, "Idle", 1.0f, glm::vec3(0.0f));
        auto actionClip = BuildMontageClip(*rig, "Slash", 0.6f, glm::vec3(0.0f, 0.4f, 0.0f));
        auto additiveClip = BuildMontageClip(*rig, "HitAdd", 0.6f, glm::vec3(0.2f, 0.0f, 0.0f));

        // 1. Override slot with mask
        auto prog = CompileSlotController(rig, idleClip, "UpperBody", false, "UpperMask");
        ok &= Check(prog != nullptr && !prog->SlotNodes.empty(), "Override EvaluateSlot compiled cleanly");
        if (!prog) return false;

        Kite::AnimatorInstanceState inst;
        inst.Initialize(prog);
        Kite::PoseEvalScratch scratch;
        inst.UpdateAndPrune(0.016f, scratch, 0);
        inst.ExecuteActiveOps(scratch, 0);
        const glm::vec3 idleHandPos = inst.GetCurrentPose().Transforms[static_cast<size_t>(handIdx)].Translation;
        ok &= Check(glm::length(idleHandPos - baseHandBind) < 1e-4f,
                    "EvaluateSlot idle is lossless pass-through");

        Kite::AnimationMontageDefinition hiDef;
        hiDef.Id = "m_hi"; hiDef.Name = "Slash"; hiDef.SlotName = "UpperBody";
        hiDef.BlendInSeconds = 0.0f; hiDef.BlendOutSeconds = 0.0f; hiDef.Priority = 10;
        std::shared_ptr<Kite::CompiledMontage> hiMontage;
        Kite::CompiledMontage::BuildFromDefinition(hiDef, *rig, actionClip, hiMontage);

        Kite::AnimationMontageDefinition loDef = hiDef;
        loDef.Id = "m_lo"; loDef.Name = "Low"; loDef.Priority = 2;
        std::shared_ptr<Kite::CompiledMontage> loMontage;
        Kite::CompiledMontage::BuildFromDefinition(loDef, *rig, additiveClip, loMontage);

        const auto h1 = inst.MontagePlay(hiMontage, "", 1.0f, 0.0f);
        const auto h2 = inst.MontagePlay(loMontage, "", 1.0f, 0.0f);
        ok &= Check(h1.Status == Kite::ActionCommandStatus::Accepted &&
                    h2.Status == Kite::ActionCommandStatus::RejectedLowerOrEqualPriority,
                    "Lower-priority montage rejected while higher-priority occupies same slot");

        inst.UpdateAndPrune(0.05f, scratch, 0);
        inst.ExecuteActiveOps(scratch, 0);
        const glm::vec3 activeHandPos = inst.GetCurrentPose().Transforms[static_cast<size_t>(handIdx)].Translation;
        ok &= Check(std::abs(activeHandPos.y - (baseHandBind.y + 0.4f)) < 1e-3f,
                    "Active Override EvaluateSlot updates masked Hand_R bone pose");

        // 2. Additive slot
        auto addProg = CompileSlotController(rig, actionClip, "UpperBody", true);
        Kite::AnimationMontageDefinition addDef;
        addDef.Id = "m_add"; addDef.Name = "Add"; addDef.SlotName = "UpperBody";
        addDef.BlendInSeconds = 0.0f; addDef.BlendOutSeconds = 0.0f;
        std::shared_ptr<Kite::CompiledMontage> addMontage;
        Kite::CompiledMontage::BuildFromDefinition(addDef, *rig, additiveClip, addMontage);

        Kite::AnimatorInstanceState addInst;
        addInst.Initialize(addProg);
        addInst.MontagePlay(addMontage, "", 1.0f, 0.0f);
        addInst.UpdateAndPrune(0.05f, scratch, 0);
        addInst.ExecuteActiveOps(scratch, 0);
        const glm::vec3 addHand = addInst.GetCurrentPose().Transforms[static_cast<size_t>(handIdx)].Translation;
        // actionClip already moved +0.4y; additive adds +0.2x on top of actionClip
        ok &= Check(std::abs(addHand.x - (baseHandBind.x + 0.2f)) < 1e-3f &&
                    std::abs(addHand.y - (baseHandBind.y + 0.4f)) < 1e-3f,
                    "EvaluateSlotAdditive layers delta cleanly atop base PoseVM stream");

        // 3. Montage pose sampling strips extracted root motion from the locomotion bone
        const int rootIdx = rig->FindBoneIndex("Root");
        const glm::vec3 bindRootPos = rig->GetBone(rootIdx)->BindTranslation;
        auto rmClip = BuildMontageClip(*rig, "RootMotionSlash", 0.5f, glm::vec3(0.0f, 0.3f, 0.0f), 1.0f);
        Kite::AnimationMontageDefinition rmDef;
        rmDef.Id = "m_rm_strip"; rmDef.Name = "RMStrip"; rmDef.SlotName = "UpperBody";
        rmDef.BlendInSeconds = 0.0f; rmDef.BlendOutSeconds = 0.0f;
        std::shared_ptr<Kite::CompiledMontage> rmMontage;
        Kite::CompiledMontage::BuildFromDefinition(rmDef, *rig, rmClip, rmMontage);

        auto fullProg = CompileSlotController(rig, idleClip, "UpperBody", false);
        Kite::AnimatorInstanceState rmInst;
        rmInst.Initialize(fullProg);
        rmInst.MontagePlay(rmMontage, "", 1.0f, 0.0f);
        for (int step = 0; step < 5; ++step) {
            rmInst.UpdateAndPrune(0.05f, scratch, 0);
            rmInst.ExecuteActiveOps(scratch, 0);
        }
        const glm::vec3 sampledRootPos = rmInst.GetCurrentPose().Transforms[static_cast<size_t>(rootIdx)].Translation;
        ok &= Check(glm::length(sampledRootPos - bindRootPos) < 1e-4f,
                    "Montage pose sampling strips extracted Root translation back to bind pose");
        ok &= Check(rmInst.ConsumeRootMotionDelta().LocalTranslation.z > 0.05f,
                    "Montage still accumulates root motion delta while pose root is stripped");
        return ok;
    }

    bool TestNotifyState1To1ParityAcrossAllExits() {
        std::cout << "[Test] M55-C1.2 Guaranteed 1 Begin : N Tick : 1 End Parity Across Complete/Stop/Preempt/Jump...\n";
        bool ok = true;
        auto rig = BuildMontageRig();
        auto idleClip = BuildMontageClip(*rig, "Idle", 1.0f, glm::vec3(0.0f));
        auto comboClip = BuildMontageClip(*rig, "Combo", 1.0f, glm::vec3(0.0f, 0.2f, 0.0f));

        Kite::AnimationMontageDefinition def;
        def.Id = "m_ns"; def.Name = "HitboxMontage"; def.SlotName = "DefaultSlot";
        def.BlendInSeconds = 0.0f; def.BlendOutSeconds = 0.0f; def.Priority = 5;
        def.Sections = {
            { "s1", "Windup", 0.0f, 0.5f, "Recovery", false, Kite::TransitionBlendMode::Crossfade, 0.0f },
            { "s2", "Recovery", 0.5f, 1.0f, "", false, Kite::TransitionBlendMode::Crossfade, 0.0f }
        };
        def.NotifyStates = {
            { "ns1", "Hitbox", 0.10f, 0.35f, "SwordLight", 1.5f, 7, true }
        };
        std::shared_ptr<Kite::CompiledMontage> montage;
        Kite::CompiledMontage::BuildFromDefinition(def, *rig, comboClip, montage);

        auto prog = CompileSlotController(rig, idleClip, "DefaultSlot");
        Kite::AnimatorInstanceState inst;
        inst.Initialize(prog);
        Kite::PoseEvalScratch scratch;

        auto countPhases = [](const std::vector<Kite::AnimationNotifyStateEvent>& list,
                              int& begins, int& ticks, int& ends, int& interruptedEnds) {
            for (const auto& e : list) {
                if (e.Phase == Kite::AnimationNotifyStatePhase::Begin) ++begins;
                else if (e.Phase == Kite::AnimationNotifyStatePhase::Tick) ++ticks;
                else if (e.Phase == Kite::AnimationNotifyStatePhase::End) {
                    ++ends;
                    if (e.Interrupted) ++interruptedEnds;
                }
            }
        };

        // Scenario A: Natural start -> tick -> end
        {
            int b = 0, t = 0, e = 0, ie = 0;
            inst.MontagePlay(montage, "Windup", 1.0f, 0.0f);
            for (int tick = 0; tick < 30; ++tick) {
                inst.UpdateAndPrune(0.02f, scratch, 0);
                inst.ExecuteActiveOps(scratch, 0);
                countPhases(inst.GetCommittedNotifyStateEvents(), b, t, e, ie);
            }
            ok &= Check(b == 1 && t >= 5 && e == 1 && ie == 0,
                        "Natural NotifyState completion emits strictly 1 Begin : N Tick : 1 non-interrupted End");
        }

        // Scenario B: Interrupted mid-window via MontageStop
        {
            inst.Reset();
            int b = 0, t = 0, e = 0, ie = 0;
            const auto h = inst.MontagePlay(montage, "Windup", 1.0f, 0.0f);
            for (int tick = 0; tick < 10; ++tick) { // t = 0.20s (inside [0.10..0.35])
                inst.UpdateAndPrune(0.02f, scratch, 0);
                inst.ExecuteActiveOps(scratch, 0);
                countPhases(inst.GetCommittedNotifyStateEvents(), b, t, e, ie);
            }
            inst.MontageStop(h.PlaybackHandle, 0.1f);
            inst.UpdateAndPrune(0.02f, scratch, 0);
            inst.ExecuteActiveOps(scratch, 0);
            countPhases(inst.GetCommittedNotifyStateEvents(), b, t, e, ie);
            for (int tick = 0; tick < 5; ++tick) {
                inst.UpdateAndPrune(0.02f, scratch, 0);
                inst.ExecuteActiveOps(scratch, 0);
                countPhases(inst.GetCommittedNotifyStateEvents(), b, t, e, ie);
            }
            ok &= Check(b == 1 && t >= 2 && e == 1 && ie == 1,
                        "MontageStop mid-window flushes strictly 1 End(Interrupted=true) with no double End");
        }

        // Scenario C: Interrupted mid-window via MontageJumpToSection
        {
            inst.Reset();
            int b = 0, t = 0, e = 0, ie = 0;
            const auto h = inst.MontagePlay(montage, "Windup", 1.0f, 0.0f);
            for (int tick = 0; tick < 9; ++tick) { // t = 0.18s
                inst.UpdateAndPrune(0.02f, scratch, 0);
                inst.ExecuteActiveOps(scratch, 0);
                countPhases(inst.GetCommittedNotifyStateEvents(), b, t, e, ie);
            }
            ok &= Check(inst.MontageJumpToSection(h.PlaybackHandle, "Recovery", false), "Jump out of Hitbox window");
            inst.UpdateAndPrune(0.02f, scratch, 0);
            inst.ExecuteActiveOps(scratch, 0);
            countPhases(inst.GetCommittedNotifyStateEvents(), b, t, e, ie);
            ok &= Check(b == 1 && e == 1 && ie == 1,
                        "MontageJumpToSection out of window flushes strictly 1 End(Interrupted=true)");
        }

        // Scenario D: Preemption by higher-priority montage mid-window
        {
            inst.Reset();
            int b = 0, t = 0, e = 0, ie = 0;
            inst.MontagePlay(montage, "Windup", 1.0f, 0.0f);
            for (int tick = 0; tick < 9; ++tick) {
                inst.UpdateAndPrune(0.02f, scratch, 0);
                inst.ExecuteActiveOps(scratch, 0);
                countPhases(inst.GetCommittedNotifyStateEvents(), b, t, e, ie);
            }
            auto hiDef = def;
            hiDef.Id = "m_hi_ns"; hiDef.Name = "Parry"; hiDef.Priority = 20; hiDef.NotifyStates.clear();
            std::shared_ptr<Kite::CompiledMontage> hiMontage;
            Kite::CompiledMontage::BuildFromDefinition(hiDef, *rig, comboClip, hiMontage);
            const auto hPre = inst.MontagePlay(hiMontage, "Windup", 1.0f, 0.0f);
            ok &= Check(hPre.Status == Kite::ActionCommandStatus::Accepted, "Higher-priority montage preempts slot");
            inst.UpdateAndPrune(0.02f, scratch, 0);
            inst.ExecuteActiveOps(scratch, 0);
            countPhases(inst.GetCommittedNotifyStateEvents(), b, t, e, ie);
            ok &= Check(b == 1 && e == 1 && ie == 1,
                        "Preemption flushes strictly 1 End(Interrupted=true) for interrupted NotifyState");
        }
        return ok;
    }

    struct MontageTestScript final : public Kite::ScriptableEntity {
        inline static std::shared_ptr<const Kite::CompiledMontage> s_MontageToPlay;
        inline static uint64_t s_LastHandle = 0;
        inline static int s_Begins = 0;
        inline static int s_Ticks = 0;
        inline static int s_Ends = 0;

        void OnCreate() override {
            RegisterAnimationNotifyStateHandler([](const Kite::AnimationNotifyStateEvent& evt) {
                if (evt.NotifyName != "ActiveFrame") return;
                if (evt.Phase == Kite::AnimationNotifyStatePhase::Begin) ++s_Begins;
                else if (evt.Phase == Kite::AnimationNotifyStatePhase::Tick) ++s_Ticks;
                else if (evt.Phase == Kite::AnimationNotifyStatePhase::End) ++s_Ends;
            });
            if (s_MontageToPlay) {
                s_LastHandle = MontagePlay(s_MontageToPlay, "", 1.0f, 0.0f);
            }
        }

        void OnDestroy() override {
            UnregisterAnimationNotifyStateHandlers();
        }
    };

    bool TestSceneMontageRootMotionWarpAndScriptableEntity() {
        std::cout << "[Test] M55-C1.2 Scene Montage RootMotionDominance + MotionWarp + ScriptableEntity...\n";
        bool ok = true;

        const bool jobInitHere = !Kite::JobSystem::IsInitialized();
        if (jobInitHere) Kite::JobSystem::Init();
        const bool physInitHere = !Kite::PhysicsEngine::IsInitialized();
        if (physInitHere) Kite::PhysicsEngine::Init();

        {
            Kite::PhysicsSettings pSettings;
            pSettings.DeterministicSimulation = true;
            Kite::PhysicsScene physicsScene(pSettings);
            Kite::Scene scene;

            auto floorEnt = scene.CreateEntity("Floor");
            floorEnt.AddComponent<Kite::TransformComponent>(glm::vec3(0.0f, -0.5f, 0.0f));
            floorEnt.AddComponent<Kite::RigidBody3D>().MotionType = Kite::BodyMotionType::Static;
            auto& floorCol = floorEnt.AddComponent<Kite::CollisionShape3D>();
            floorCol.ShapeType = Kite::CollisionShapeType::Box;
            floorCol.HalfExtent = glm::vec3(30.0f, 0.5f, 30.0f);

            auto rig = BuildMontageRig();
            auto baseClip = BuildMontageClip(*rig, "Idle", 1.0f, glm::vec3(0.0f), 0.0f);
            auto leapClip = BuildMontageClip(*rig, "LeapAttack", 0.5f, glm::vec3(0.0f, 0.3f, 0.0f), 1.0f);

            Kite::AnimationMontageDefinition mDef;
            mDef.Id = "m_leap"; mDef.Name = "Leap"; mDef.SlotName = "DefaultSlot";
            mDef.BlendInSeconds = 0.0f; mDef.BlendOutSeconds = 0.0f;
            mDef.RootMotionDominance = true;
            mDef.NotifyStates = {
                { "ns_act", "ActiveFrame", 0.05f, 0.40f, "Sweep", 2.0f, 1, false }
            };
            mDef.MotionWarpWindows = {
                { "mw_leap", "LeapToTarget", "Boss", 0.05f, 0.45f, true, true, false, 0.0f, 0.0f, 1.0f }
            };
            std::shared_ptr<Kite::CompiledMontage> montage;
            Kite::CompiledMontage::BuildFromDefinition(mDef, *rig, leapClip, montage);

            auto prog = CompileSlotController(rig, baseClip, "DefaultSlot");
            auto sm = std::make_shared<Kite::AnimationStateMachine>("SM");
            sm->BindCompiledProgram(prog);
            auto anim = std::make_shared<Kite::Animator>(rig);
            anim->SetStateMachine(sm);

            auto hero = scene.CreateEntity("Hero");
            hero.AddComponent<Kite::TransformComponent>(glm::vec3(0.0f));
            auto& ac = hero.AddComponent<Kite::AnimatorComponent>(anim);
            ac.ApplyRootMotion = true;
            auto& cc = hero.AddComponent<Kite::CharacterControllerComponent>();
            cc.ConsumeRootMotion = true;
            auto& mwc = hero.AddComponent<Kite::MotionWarpTargetComponent>();
            mwc.SetTarget("Boss", glm::dvec3(0.0, 0.0, 3.0));

            MontageTestScript::s_MontageToPlay = montage;
            MontageTestScript::s_LastHandle = 0;
            MontageTestScript::s_Begins = 0;
            MontageTestScript::s_Ticks = 0;
            MontageTestScript::s_Ends = 0;

            auto& stack = hero.AddComponent<Kite::ScriptStackComponent>();
            Kite::ScriptSlot slot;
            slot.SlotID = Kite::UUID(5501u);
            slot.Enabled = true;
            slot.Bind<MontageTestScript>("MontageTestScript");
            stack.Slots.push_back(std::move(slot));

            scene.OnRuntimeStart(&physicsScene);
            const Kite::Timestep dt(1.0f / 60.0f);
            for (int tick = 0; tick < 36; ++tick) {
                scene.ExecuteFixedTick(dt, &physicsScene);
            }

            ok &= Check(MontageTestScript::s_LastHandle != 0 && MontageTestScript::s_Begins == 1 &&
                        MontageTestScript::s_Ticks >= 5 && MontageTestScript::s_Ends == 1,
                        "ScriptableEntity MontagePlay & RegisterAnimationNotifyStateHandler observed 1 Begin : N Tick : 1 End");
            MontageTestScript::s_MontageToPlay.reset();
            ok &= Check(hero.GetComponent<Kite::MotionWarpTargetComponent>().LastStepWarped ||
                        hero.GetComponent<Kite::TransformComponent>().Translation.z > 2.2f,
                        "Dominant Montage MotionWarp propelled CharacterController toward Boss target (z=3.0)");
            ok &= Check(hero.GetComponent<Kite::TransformComponent>().Translation.z > 2.2f,
                        "Hero arrived near Boss target (z > 2.2m from 1.0m authored clip)");
            scene.OnRuntimeStop(&physicsScene);
        }

        if (physInitHere && Kite::PhysicsEngine::IsInitialized()) Kite::PhysicsEngine::Shutdown();
        if (jobInitHere && Kite::JobSystem::IsInitialized()) Kite::JobSystem::Shutdown();
        return ok;
    }

    bool TestMontageAssetCodecAndCookerRoundTrip() {
        std::cout << "[Test] M55-C1.2 AnimationAssetCodec, MontageCooker & KTDC MNTG Round-Trip...\n";
        bool ok = true;

        const std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "kite_m55_c12_montage_test";
        std::error_code ec;
        std::filesystem::remove_all(tempDir, ec);
        std::filesystem::create_directories(tempDir, ec);
        struct TempGuard {
            std::filesystem::path Dir;
            ~TempGuard() {
                std::error_code e;
                std::filesystem::remove_all(Dir, e);
            }
        } guard{ tempDir };

        auto rig = BuildMontageRig();
        Kite::SkeletonDefinition skelDef;
        skelDef.Id = "skel_m55";
        skelDef.Name = "M55Rig";
        skelDef.CompatibilitySignature = Kite::SkeletonDefinition::ComputeSignature(rig->GetBones());
        skelDef.Bones = rig->GetBones();
        const std::filesystem::path skelPath = tempDir / "Rig.kiteasset";
        ok &= Check(Kite::AnimationAssetCodec::SaveSkeleton(skelPath.string(), skelDef), "SaveSkeleton succeeds");

        auto clip = BuildMontageClip(*rig, "AttackClip", 0.8f, glm::vec3(0.0f, 0.35f, 0.0f), 1.2f);
        Kite::AnimationClipDefinition clipDef;
        clipDef.Id = "clip_m55";
        clipDef.Name = "AttackClip";
        clipDef.SkeletonRef = "Rig.kiteasset";
        clipDef.CompatibilitySignature = skelDef.CompatibilitySignature;
        clipDef.Duration = clip->GetDuration();
        clipDef.FrameRate = 60.0f;
        clipDef.Channels = clip->GetChannels();
        clipDef.RootMotion = clip->GetRootMotion();
        const std::filesystem::path clipPath = tempDir / "Attack.kiteasset";
        ok &= Check(Kite::AnimationAssetCodec::SaveAnimationClip(clipPath.string(), clipDef), "SaveAnimationClip succeeds");

        Kite::AnimationMontageDefinition mDef;
        mDef.Id = "montage_m55";
        mDef.Name = "HeavyCombo";
        mDef.SkeletonRef = "Rig.kiteasset";
        mDef.CompatibilitySignature = skelDef.CompatibilitySignature;
        mDef.ClipRef = "Attack.kiteasset";
        mDef.SlotName = "FullBody";
        mDef.BlendInSeconds = 0.1f;
        mDef.BlendOutSeconds = 0.2f;
        mDef.Priority = 7;
        mDef.RootMotionDominance = true;
        mDef.Sections = {
            { "sec1", "Part1", 0.0f, 0.4f, "Part2", false, Kite::TransitionBlendMode::Inertialize, 0.08f },
            { "sec2", "Part2", 0.4f, 0.8f, "", false, Kite::TransitionBlendMode::Crossfade, 0.1f }
        };
        mDef.NotifyStates = {
            { "ns_hb", "HitboxWindow", 0.15f, 0.55f, "HeavySlash", 42.5f, 3, true }
        };
        mDef.MotionWarpWindows = {
            { "mw_lunge", "Lunge", "TargetEnemy", 0.1f, 0.5f, true, true, false, 8.0f, 6.0f, 1.0f }
        };

        const std::filesystem::path montagePath = tempDir / "HeavyCombo.kiteasset";
        ok &= Check(Kite::AnimationAssetCodec::SaveAnimationMontage(montagePath.string(), mDef),
                    "SaveAnimationMontage succeeds");
        ok &= Check(Kite::AssetDSL::PeekAssetKindFromFile(montagePath) == Kite::AssetKind::AnimationMontage,
                    "AssetDSL::PeekAssetKindFromFile identifies AnimationMontage");

        Kite::AnimationMontageDefinition loadedDef;
        std::string err;
        ok &= Check(Kite::AnimationAssetCodec::LoadAnimationMontage(montagePath.string(), loadedDef, &err),
                    "LoadAnimationMontage succeeds");
        ok &= Check(loadedDef.Sections.size() == 2 && loadedDef.NotifyStates.size() == 1 &&
                    loadedDef.NotifyStates[0].NotifyName == "HitboxWindow" &&
                    loadedDef.MotionWarpWindows.size() == 1 &&
                    loadedDef.MotionWarpWindows[0].WindowName == "Lunge",
                    "AnimationAssetCodec round-trips Montage Sections, NotifyStates & MotionWarpWindows");

        Kite::SHA256Digest profileHash{};
        Kite::SHA256Digest contentHash{};
        profileHash.Bytes.fill(0x11);
        contentHash.Bytes.fill(0x22);
        const auto productKey = Kite::MontageCooker::ComputeMontageProductKey(
            12345ull, "HeavyCombo.kiteasset", contentHash, profileHash);
        std::vector<uint8_t> ktdcBytes;
        ok &= Check(Kite::MontageCooker::CookMontageBinary(montagePath, productKey, ktdcBytes, err),
                    "MontageCooker::CookMontageBinary produces KTDC MNTG binary");

        std::shared_ptr<Kite::CompiledMontage> cookedMontage;
        ok &= Check(Kite::CompiledMontage::DeserializeFromKTDC(ktdcBytes, cookedMontage, &err) && cookedMontage != nullptr,
                    "CompiledMontage::DeserializeFromKTDC succeeds");
        if (cookedMontage) {
            ok &= Check(cookedMontage->Name == "HeavyCombo" && cookedMontage->SlotName == "FullBody" &&
                        cookedMontage->Sections.size() == 2 && cookedMontage->NotifyStates.size() == 1 &&
                        cookedMontage->MotionWarpWindows.size() == 1 && cookedMontage->Clip != nullptr,
                        "Cooked KTDC MNTG CompiledMontage contains sections, notifies, warp windows and quantized Clip");
        }
        return ok;
    }

} // namespace

int main() {
    std::cout << std::unitbuf;
    bool ok = true;
    ok &= TestMontageSectionChainingAndJump();
    ok &= TestEvaluateSlotIdleAndBlending();
    ok &= TestNotifyState1To1ParityAcrossAllExits();
    ok &= TestSceneMontageRootMotionWarpAndScriptableEntity();
    ok &= TestMontageAssetCodecAndCookerRoundTrip();

    if (ok) {
        std::cout << "KiteM55MontageAndNotifyStateTests: ALL PASSED\n";
        return 0;
    }
    std::cerr << "KiteM55MontageAndNotifyStateTests: FAILED\n";
    return 1;
}
