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
#include <Kite/DataComponents.hpp>
#include <Kite/AnimationComponents.hpp>
#include <Kite/PhysicsComponents.hpp>
#include <Kite/SceneAnimationSystem.hpp>
#include <Kite/Skeleton.hpp>
#include <Kite/AnimationAssetCodec.hpp>
#include <Kite/AnimationClip.hpp>
#include <Kite/AnimationDefinition.hpp>
#include <Kite/AnimationResources.hpp>
#include <Kite/AnimationStateMachine.hpp>
#include <Kite/CompiledControllerProgram.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/Animator.hpp>
#include <Kite/SkeletalMesh.hpp>
#include <Kite/PhysicsScene.hpp>
#include <Kite/JobSystem.hpp>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cmath>
#include <cstring>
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

    void ComputeInverseBindMatrices(Kite::Skeleton& rig) {
        const size_t count = rig.GetBoneCount();
        std::vector<glm::mat4> globals(count, glm::mat4(1.0f));
        for (size_t i = 0; i < count; ++i) {
            const Kite::Bone* bone = rig.GetBone(static_cast<int>(i));
            if (bone->ParentID >= 0 && bone->ParentID < static_cast<int>(count)) {
                globals[i] = globals[static_cast<size_t>(bone->ParentID)] * bone->LocalTransform;
            } else {
                globals[i] = bone->LocalTransform;
            }
            if (auto* mutableBone = rig.GetBone(static_cast<int>(i))) {
                mutableBone->InverseBindMatrix = glm::inverse(globals[i]);
            }
        }
        rig.RebuildDerivedData();
    }

    std::shared_ptr<Kite::Skeleton> BuildHumanoidLegRig(bool reverseArmOrder = false) {
        auto rig = std::make_shared<Kite::Skeleton>("HumanoidLegRig");
        const int hips = rig->AddBone(MakeBone("Hips", -1, glm::vec3(0.0f, 0.90f, 0.0f)));
        const int spine = rig->AddBone(MakeBone("Spine", hips, glm::vec3(0.0f, 0.30f, 0.0f)));
        if (reverseArmOrder) {
            rig->AddBone(MakeBone("Hand_R", spine, glm::vec3(0.35f, 0.15f, 0.0f)));
            rig->AddBone(MakeBone("Head", spine, glm::vec3(0.0f, 0.35f, 0.0f)));
        } else {
            rig->AddBone(MakeBone("Head", spine, glm::vec3(0.0f, 0.35f, 0.0f)));
            rig->AddBone(MakeBone("Hand_R", spine, glm::vec3(0.35f, 0.15f, 0.0f)));
        }

        const int lHip = rig->AddBone(MakeBone("LeftUpLeg", hips, glm::vec3(-0.12f, -0.05f, 0.0f)));
        const int lKnee = rig->AddBone(MakeBone("LeftLeg", lHip, glm::vec3(0.0f, -0.40f, 0.0f)));
        rig->AddBone(MakeBone("LeftFoot", lKnee, glm::vec3(0.0f, -0.40f, 0.0f)));

        const int rHip = rig->AddBone(MakeBone("RightUpLeg", hips, glm::vec3(0.12f, -0.05f, 0.0f)));
        const int rKnee = rig->AddBone(MakeBone("RightLeg", rHip, glm::vec3(0.0f, -0.40f, 0.0f)));
        rig->AddBone(MakeBone("RightFoot", rKnee, glm::vec3(0.0f, -0.40f, 0.0f)));

        ComputeInverseBindMatrices(*rig);
        return rig;
    }

    std::shared_ptr<Kite::AnimationClip> BuildPoseClip(
        const std::string& name,
        const Kite::Skeleton& rig,
        float duration,
        float hipHeightOffset,
        float handLift) {
        (void)rig;
        auto clip = std::make_shared<Kite::AnimationClip>(name, duration, 30.0f);

        {
            Kite::AnimationChannel ch;
            ch.BoneName = "Hips";
            ch.PositionsInterpolation = Kite::AnimationInterpolation::Linear;
            ch.RotationsInterpolation = Kite::AnimationInterpolation::Linear;
            ch.Positions.push_back({ 0.0f, glm::vec3(0.0f, 0.90f + hipHeightOffset, 0.0f) });
            ch.Positions.push_back({ duration, glm::vec3(0.0f, 0.90f + hipHeightOffset, 0.0f) });
            ch.Rotations.push_back({ 0.0f, glm::quat(1.0f, 0.0f, 0.0f, 0.0f) });
            ch.Rotations.push_back({ duration, glm::quat(1.0f, 0.0f, 0.0f, 0.0f) });
            clip->AddChannel(ch);
        }
        {
            Kite::AnimationChannel ch;
            ch.BoneName = "Hand_R";
            ch.PositionsInterpolation = Kite::AnimationInterpolation::Linear;
            ch.Positions.push_back({ 0.0f, glm::vec3(0.35f, 0.15f + handLift, 0.0f) });
            ch.Positions.push_back({ duration * 0.5f, glm::vec3(0.35f, 0.35f + handLift, 0.0f) });
            ch.Positions.push_back({ duration, glm::vec3(0.35f, 0.15f + handLift, 0.0f) });
            clip->AddChannel(ch);
        }
        return clip;
    }

    std::shared_ptr<Kite::Animator> CreateCompiledAnimator(
        const std::shared_ptr<Kite::Skeleton>& rig,
        const std::shared_ptr<Kite::AnimationClip>& idleClip,
        const std::shared_ptr<Kite::AnimationClip>& walkClip,
        const std::shared_ptr<Kite::AnimationClip>& actionClip) {
        Kite::AnimatorControllerDefinition def;
        def.Id = Kite::GenerateAnimationId();
        def.Name = "M29CTestController";
        def.CompatibilitySignature = Kite::SkeletonDefinition::ComputeSignature(rig->GetBones());

        Kite::ParameterDefinition speedParam;
        speedParam.Id = Kite::GenerateAnimationId();
        speedParam.Name = "Speed";
        speedParam.Type = Kite::AnimatorParameterType::Float;
        speedParam.Default = 0.0f;
        def.Parameters.push_back(speedParam);

        Kite::StateDefinition idleState;
        idleState.Id = Kite::GenerateAnimationId();
        idleState.Name = "Idle";
        idleState.NodeType = Kite::AnimationNodeType::Clip;
        idleState.MotionAssetRef = "clip://idle";
        idleState.Loop = true;

        Kite::StateDefinition walkState;
        walkState.Id = Kite::GenerateAnimationId();
        walkState.Name = "Walk";
        walkState.NodeType = Kite::AnimationNodeType::Clip;
        walkState.MotionAssetRef = "clip://walk";
        walkState.Loop = true;

        def.EntryStateId = idleState.Id;
        def.States.push_back(idleState);
        def.States.push_back(walkState);

        Kite::TransitionDefinition tr;
        tr.Id = Kite::GenerateAnimationId();
        tr.FromState = idleState.Id;
        tr.ToState = walkState.Id;
        tr.CrossfadeSeconds = 0.25f;
        tr.BlendMode = Kite::TransitionBlendMode::Inertialize;
        Kite::ConditionDefinition cond;
        cond.Parameter = speedParam.Id;
        cond.Operator = Kite::ConditionOperator::Greater;
        cond.Operand = 0.5f;
        tr.AllConditions.push_back(cond);
        def.Transitions.push_back(tr);

        Kite::AvatarMaskDefinition upperMask;
        upperMask.Id = Kite::GenerateAnimationId();
        upperMask.Name = "UpperArm";
        upperMask.DefaultIncluded = false;
        upperMask.BoneWeights.push_back({ "Hand_R", 1.0f });
        def.Masks.push_back(upperMask);

        Kite::AnimationLayerDefinition layer;
        layer.Id = Kite::GenerateAnimationId();
        layer.Name = "UpperOverride";
        layer.Mode = Kite::AnimationLayerMode::Override;
        layer.DefaultWeight = 1.0f;
        layer.MaskId = upperMask.Id;
        def.Layers.push_back(layer);

        Kite::OneShotActionDefinition act;
        act.Id = Kite::GenerateAnimationId();
        act.Name = "Wave";
        act.ClipRef = "clip://action";
        act.LayerId = layer.Id;
        act.MaskId = upperMask.Id;
        act.FadeInSeconds = 0.05f;
        act.FadeOutSeconds = 0.05f;
        act.FadeMode = Kite::TransitionBlendMode::Inertialize;
        def.Actions.push_back(act);

        std::unordered_map<std::string, std::shared_ptr<const Kite::AnimationClip>> clips;
        clips["clip://idle"] = idleClip;
        clips["clip://walk"] = walkClip;
        clips["clip://action"] = actionClip;

        std::string diag;
        auto program = Kite::CompiledControllerProgram::Compile(def, rig, clips, &diag);
        if (!program) {
            std::cerr << "Program compile failed: " << diag << "\n";
            return nullptr;
        }

        auto sm = std::make_shared<Kite::AnimationStateMachine>("M29CTestSM");
        sm->SetResourceRig(rig);
        sm->SetSourceDefinition(def);
        sm->BindCompiledProgram(program);

        auto animator = std::make_shared<Kite::Animator>(rig);
        animator->SetStateMachine(sm);
        return animator;
    }

    std::shared_ptr<const Kite::SkeletalMesh> CreateMinimalSkeletalMesh(const std::shared_ptr<Kite::Skeleton>& rig) {
        Kite::SkeletalMeshData data;
        data.Name = "M29CMinimalSkinnedMesh";
        data.SkeletonRef = rig;

        for (int i = 0; i < 3; ++i) {
            Kite::SkeletalVertex v;
            v.Position = glm::vec3(static_cast<float>(i) * 0.2f, 0.0f, 0.0f);
            v.SetNormal(glm::vec3(0.0f, 1.0f, 0.0f));
            v.SetTangent(glm::vec4(1.0f, 0.0f, 0.0f, 1.0f));
            v.SetJointIndices(glm::uvec4(0, 0, 0, 0));
            v.SetJointWeights(glm::vec4(1.0f, 0.0f, 0.0f, 0.0f));
            data.Vertices.push_back(v);
        }
        data.Indices = { 0, 1, 2 };
        Kite::SkeletalSubmesh sm;
        sm.MaterialSlot = 0;
        sm.FirstIndex = 0;
        sm.IndexCount = 3;
        data.Submeshes.push_back(sm);
        Kite::SkeletalMaterialSlot slot;
        slot.Id = "Default";
        slot.Name = "Default";
        data.MaterialSlots.push_back(slot);

        std::string diag;
        return Kite::SkeletalMesh::Create(std::move(data), &diag);
    }

    Kite::FootIKConfig MakeFootIKConfig() {
        Kite::FootIKConfig cfg;
        cfg.Enabled = true;
        cfg.PelvisBoneName = "Hips";
        cfg.MaxPelvisStepDown = 0.45f;
        cfg.MaxPelvisStepUp = 0.20f;
        cfg.PelvisSmoothSpeed = 16.0f;
        cfg.FootSmoothSpeed = 20.0f;

        Kite::TwoBoneIKChainConfig left;
        left.Label = "LeftLeg";
        left.HipBoneName = "LeftUpLeg";
        left.KneeBoneName = "LeftLeg";
        left.AnkleBoneName = "LeftFoot";
        left.FootSoleHeight = 0.05f;
        left.TraceStartAboveAnkle = 0.45f;
        left.TraceMaxDistance = 1.2f;
        left.SphereRadius = 0.04f;
        cfg.Feet.push_back(left);

        Kite::TwoBoneIKChainConfig right;
        right.Label = "RightLeg";
        right.HipBoneName = "RightUpLeg";
        right.KneeBoneName = "RightLeg";
        right.AnkleBoneName = "RightFoot";
        right.FootSoleHeight = 0.05f;
        right.TraceStartAboveAnkle = 0.45f;
        right.TraceMaxDistance = 1.2f;
        right.SphereRadius = 0.04f;
        cfg.Feet.push_back(right);

        return cfg;
    }

    bool TestCompiledControllerModularity() {
        std::cout << "[Test] CompiledControllerProgram split modularity (Idle->Walk inertialize, action layer, snapshot)...\n";
        bool ok = true;

        auto rig = BuildHumanoidLegRig();
        auto idleClip = BuildPoseClip("Idle", *rig, 1.0f, 0.0f, 0.0f);
        auto walkClip = BuildPoseClip("Walk", *rig, 1.0f, 0.05f, 0.0f);
        auto actionClip = BuildPoseClip("Wave", *rig, 0.5f, 0.0f, 0.40f);

        auto animator = CreateCompiledAnimator(rig, idleClip, walkClip, actionClip);
        if (!Check(animator != nullptr, "Compiled animator created")) return false;

        animator->Update(1.0f / 60.0f);
        ok &= Check(animator->GetCurrentStateName() == "Idle", "Initial state is Idle");

        animator->SetFloat("Speed", 1.5f);
        animator->Update(1.0f / 60.0f);
        ok &= Check(animator->GetCurrentStateName() == "Walk", "Transitioned to Walk via parameter");
        ok &= Check(animator->GetStateMachine()->GetInstanceState().IsInertializing(),
                    "Inertialize transition active immediately after transition");

        const auto actionRes = animator->TriggerAction("Wave");
        ok &= Check(actionRes.Status == Kite::ActionCommandStatus::Accepted, "OneShotAction 'Wave' accepted");
        ok &= Check(animator->IsActionActive(actionRes.PlaybackHandle), "OneShotAction 'Wave' reports active");

        for (int i = 0; i < 6; ++i) {
            animator->Update(1.0f / 60.0f);
        }

        const int handIdx = rig->FindBoneIndex("Hand_R");
        ok &= Check(handIdx >= 0, "Hand_R exists in rig");
        if (handIdx >= 0) {
            const float handY = animator->GetCurrentPose().Transforms[static_cast<size_t>(handIdx)].Translation.y;
            ok &= Check(handY > 0.30f, "Upper-body override action lifted Hand_R");
        }

        Kite::AnimatorStateSnapshot snap;
        animator->CaptureSnapshot(snap);
        ok &= Check(snap.CurrentStateName == "Walk", "Captured snapshot records Walk state");

        animator->Reset();
        ok &= Check(animator->GetCurrentStateName() == "Idle", "Reset restored Idle state");
        ok &= Check(animator->RestoreSnapshot(snap, true, 0.1f), "RestoreSnapshot with inertialization succeeded");
        ok &= Check(animator->GetCurrentStateName() == "Walk", "Restored snapshot returned to Walk state");

        return ok;
    }

    bool TestBoneSocketCachingAndInvalidation() {
        std::cout << "[Test] BoneSocket lookup cache & invalidation...\n";
        bool ok = true;

        auto rig1 = BuildHumanoidLegRig(false);
        auto rig2 = BuildHumanoidLegRig(true);
        auto idleClip = BuildPoseClip("Idle", *rig1, 1.0f, 0.0f, 0.0f);
        auto walkClip = BuildPoseClip("Walk", *rig1, 1.0f, 0.0f, 0.0f);
        auto actionClip = BuildPoseClip("Wave", *rig1, 0.5f, 0.0f, 0.2f);

        Kite::Scene scene;
        auto actor = scene.CreateEntity("AnimatedActor");
        actor.AddComponent<Kite::TransformComponent>(glm::vec3(2.0f, 0.0f, 0.0f));
        auto& animComp = actor.AddComponent<Kite::AnimatorComponent>();
        animComp.AnimatorInstance = CreateCompiledAnimator(rig1, idleClip, walkClip, actionClip);
        if (!Check(animComp.AnimatorInstance != nullptr, "Actor animator initialized")) return false;

        auto socketEntity = scene.CreateEntity("WeaponSocket");
        socketEntity.AddComponent<Kite::TransformComponent>();
        socketEntity.AddComponent<Kite::HierarchyComponent>(static_cast<entt::entity>(actor));
        auto& sock = socketEntity.AddComponent<Kite::BoneSocketComponent>();
        sock.BoneName = "Hand_R";
        sock.LocalPosition = glm::vec3(0.05f, 0.0f, 0.0f);

        scene.OnRuntimeStart(nullptr);
        scene.ExecuteAnimationVFXPhase(Kite::Timestep(1.0f / 60.0f), nullptr);

        const int expectedHandIdx1 = rig1->FindBoneIndex("Hand_R");
        ok &= Check(sock.CachedBoneIndex == expectedHandIdx1, "Tick 1 cached Hand_R bone index");
        ok &= Check(sock.CachedRigStructureHash == rig1->GetStructureHash(), "Tick 1 cached rig structure hash");
        ok &= Check(sock.CachedSkeletonPtr == reinterpret_cast<std::uintptr_t>(rig1.get()), "Tick 1 cached skeleton ptr");
        ok &= Check(!sock.HasCachedBindPose, "Animated target does not cache static bind pose");
        ok &= Check(sock.HasValidWorldTransform, "Socket produced valid world transform on tick 1");

        const glm::vec3 handPosTick1(sock.LastValidWorldTransform[3]);
        ok &= Check(std::abs(handPosTick1.x - (2.0f + 0.35f + 0.05f)) < 1e-3f, "Socket world X includes Hand_R + local socket offset");

        // Rename target bone -> cache must invalidate & resolve Head
        sock.BoneName = "Head";
        scene.ExecuteAnimationVFXPhase(Kite::Timestep(1.0f / 60.0f), nullptr);
        const int expectedHeadIdx1 = rig1->FindBoneIndex("Head");
        ok &= Check(sock.CachedBoneIndex == expectedHeadIdx1, "BoneName edit invalidated cache and resolved Head");
        ok &= Check(sock.CachedBoneName == "Head", "CachedBoneName updated to Head");

        // Swap rig structure on target animator -> cache must invalidate & resolve Head's new index in rig2
        auto clip2 = BuildPoseClip("Idle2", *rig2, 1.0f, 0.0f, 0.0f);
        animComp.AnimatorInstance = CreateCompiledAnimator(rig2, clip2, clip2, clip2);
        scene.ExecuteAnimationVFXPhase(Kite::Timestep(1.0f / 60.0f), nullptr);
        const int expectedHeadIdx2 = rig2->FindBoneIndex("Head");
        ok &= Check(expectedHeadIdx2 != expectedHeadIdx1, "Reordered rig changed Head index as test precondition");
        ok &= Check(sock.CachedBoneIndex == expectedHeadIdx2, "Skeleton swap invalidated cache to new Head index");
        ok &= Check(sock.CachedRigStructureHash == rig2->GetStructureHash(), "CachedRigStructureHash updated to rig2");

        // Static SkeletalMeshComponent without AnimatorComponent -> bind pose matrix cache must engage
        auto staticActor = scene.CreateEntity("StaticSkinnedActor");
        staticActor.AddComponent<Kite::TransformComponent>(glm::vec3(-4.0f, 0.0f, 0.0f));
        staticActor.AddComponent<Kite::SkeletalMeshComponent>(CreateMinimalSkeletalMesh(rig1));

        auto staticSocket = scene.CreateEntity("StaticSocket");
        staticSocket.AddComponent<Kite::TransformComponent>();
        staticSocket.AddComponent<Kite::HierarchyComponent>(static_cast<entt::entity>(staticActor));
        auto& staticSock = staticSocket.AddComponent<Kite::BoneSocketComponent>();
        staticSock.BoneName = "Head";

        scene.ExecuteAnimationVFXPhase(Kite::Timestep(1.0f / 60.0f), nullptr);
        ok &= Check(staticSock.HasCachedBindPose, "Static SkeletalMesh target cached object-from-joint bind pose");
        ok &= Check(staticSock.CachedBoneIndex == expectedHeadIdx1, "Static SkeletalMesh socket cached Head index");
        const glm::vec3 staticPosTick1(staticSock.LastValidWorldTransform[3]);
        scene.ExecuteAnimationVFXPhase(Kite::Timestep(1.0f / 60.0f), nullptr);
        const glm::vec3 staticPosTick2(staticSock.LastValidWorldTransform[3]);
        ok &= Check(glm::length(staticPosTick1 - staticPosTick2) < 1e-6f, "Static socket cached bind-pose transform stable across ticks");

        scene.OnRuntimeStop(nullptr);
        return ok;
    }

    struct FootIKRunCapture {
        std::vector<std::vector<glm::mat4>> GlobalMatricesPerActor;
        std::vector<Kite::FootIKRuntimeState> RuntimeStates;
    };

    FootIKRunCapture RunFootIKCohort(bool forceSerial) {
        Kite::SceneAnimationSystem::SetForceSerialFootIKForTests(forceSerial);

        Kite::Scene scene;
        Kite::PhysicsScene physicsScene;

        auto rig = BuildHumanoidLegRig(false);
        auto idleClip = BuildPoseClip("Idle", *rig, 1.0f, 0.0f, 0.0f);
        auto walkClip = BuildPoseClip("Walk", *rig, 1.0f, 0.0f, 0.0f);
        auto actionClip = BuildPoseClip("Wave", *rig, 0.5f, 0.0f, 0.0f);

        constexpr int kActorCount = 32;
        std::vector<Kite::Entity> actors;
        actors.reserve(kActorCount);

        for (int i = 0; i < kActorCount; ++i) {
            const float x = static_cast<float>(i) * 4.0f;
            const float floorTopY = (i % 2 == 0) ? 0.0f : 0.14f;

            // Static floor slab directly under actor i's feet
            Kite::BoxBodyProps floor;
            floor.Position = glm::vec3(x, floorTopY - 0.5f, 0.0f);
            floor.HalfExtent = glm::vec3(1.5f, 0.5f, 1.5f);
            floor.IsDynamic = false;
            floor.UserData = static_cast<uint64_t>(1000 + i);
            physicsScene.CreateBox(floor);

            auto actor = scene.CreateEntity("IKActor_" + std::to_string(i));
            actor.AddComponent<Kite::TransformComponent>(glm::vec3(x, 0.0f, 0.0f));
            auto& anim = actor.AddComponent<Kite::AnimatorComponent>();
            anim.AnimatorInstance = CreateCompiledAnimator(rig, idleClip, walkClip, actionClip);
            auto& ik = actor.AddComponent<Kite::FootIKComponent>();
            ik.Enabled = true;
            ik.Config = MakeFootIKConfig();
            actors.push_back(actor);
        }

        scene.OnRuntimeStart(&physicsScene);
        for (int tick = 0; tick < 3; ++tick) {
            scene.ExecuteAnimationVFXPhase(Kite::Timestep(1.0f / 60.0f), &physicsScene);
        }

        FootIKRunCapture capture;
        capture.GlobalMatricesPerActor.reserve(kActorCount);
        capture.RuntimeStates.reserve(kActorCount);
        for (const auto& actor : actors) {
            const auto& anim = actor.GetComponent<Kite::AnimatorComponent>();
            const auto& ik = actor.GetComponent<Kite::FootIKComponent>();
            capture.GlobalMatricesPerActor.push_back(anim.AnimatorInstance->GetGlobalMatrices());
            capture.RuntimeStates.push_back(ik.RuntimeState);
        }

        scene.OnRuntimeStop(&physicsScene);
        Kite::SceneAnimationSystem::SetForceSerialFootIKForTests(false);
        return capture;
    }

    bool TestParallelFootIKParityAndNullFallback() {
        std::cout << "[Test] Parallel 3-phase Foot IK serial-vs-parallel bit-exact parity + null physics fallback...\n";
        bool ok = true;

        const bool initializedHere = !Kite::JobSystem::IsInitialized();
        if (initializedHere) {
            Kite::JobSystem::Init();
        }
        ok &= Check(Kite::JobSystem::GetTotalThreadCount() > 1, "JobSystem active with multiple threads");

        const FootIKRunCapture serial = RunFootIKCohort(true);
        const FootIKRunCapture parallel = RunFootIKCohort(false);

        ok &= Check(serial.GlobalMatricesPerActor.size() == parallel.GlobalMatricesPerActor.size(), "Actor capture count matches");
        bool sawNonZeroAdjustment = false;
        for (size_t i = 0; i < serial.GlobalMatricesPerActor.size(); ++i) {
            const auto& sMats = serial.GlobalMatricesPerActor[i];
            const auto& pMats = parallel.GlobalMatricesPerActor[i];
            ok &= Check(sMats.size() == pMats.size() && !sMats.empty(), "Bone matrix count matches per actor");
            if (sMats.size() == pMats.size()) {
                const int cmp = std::memcmp(sMats.data(), pMats.data(), sMats.size() * sizeof(glm::mat4));
                ok &= Check(cmp == 0, "Serial vs Parallel Foot IK bone matrices are bit-for-bit identical");
            }
            const auto& sState = serial.RuntimeStates[i];
            const auto& pState = parallel.RuntimeStates[i];
            ok &= Check(std::memcmp(&sState.SmoothedPelvisOffsetY, &pState.SmoothedPelvisOffsetY, sizeof(float)) == 0,
                        "SmoothedPelvisOffsetY bit-exact between serial and parallel");
            ok &= Check(sState.SmoothedFootOffsetY == pState.SmoothedFootOffsetY,
                        "SmoothedFootOffsetY vector exact between serial and parallel");
            if (std::abs(pState.SmoothedPelvisOffsetY) > 1e-4f) {
                sawNonZeroAdjustment = true;
            }
        }
        ok &= Check(sawNonZeroAdjustment, "Foot IK actively solved terrain height adjustment on actors");

        // Null physics fallback test
        {
            Kite::Scene scene;
            auto rig = BuildHumanoidLegRig(false);
            auto idleClip = BuildPoseClip("Idle", *rig, 1.0f, 0.0f, 0.0f);
            auto actor = scene.CreateEntity("NullPhysicsActor");
            actor.AddComponent<Kite::TransformComponent>(glm::vec3(0.0f));
            auto& anim = actor.AddComponent<Kite::AnimatorComponent>();
            anim.AnimatorInstance = CreateCompiledAnimator(rig, idleClip, idleClip, idleClip);
            auto& ik = actor.AddComponent<Kite::FootIKComponent>();
            ik.Enabled = true;
            ik.Config = MakeFootIKConfig();
            ik.RuntimeState.SmoothedPelvisOffsetY = 0.123f;
            ik.RuntimeState.ContinuityValid = true;

            scene.OnRuntimeStart(nullptr);
            scene.ExecuteAnimationVFXPhase(Kite::Timestep(1.0f / 60.0f), nullptr);
            ok &= Check(ik.RuntimeState.SmoothedPelvisOffsetY == 0.0f && !ik.RuntimeState.ContinuityValid,
                        "Null physicsScene cleanly resets FootIKRuntimeState");
            ok &= Check(ik.Diagnostic.find("PhysicsScene is unavailable") != std::string::npos,
                        "Null physicsScene reports expected fallback diagnostic");
            scene.OnRuntimeStop(nullptr);
        }

        if (initializedHere) {
            Kite::JobSystem::Shutdown();
        }
        return ok;
    }

    bool TestFootIKHighStepClamping() {
        std::cout << "[Test] Foot IK high-step vertical shift clamping & hip clearance...\n";
        bool ok = true;

        auto rig = BuildHumanoidLegRig(false);
        std::vector<size_t> evalOrder;
        ok &= Check(rig->BuildEvaluationOrder(evalOrder), "Build evaluation order for FootIK clamp test");

        Kite::AnimationPose pose;
        pose.Resize(rig->GetBoneCount());
        pose.InitFromSkeletonBindPose(*rig);

        Kite::FootIKConfig cfg = MakeFootIKConfig();
        Kite::FootIKRuntimeState state;
        auto tallObstacleTrace = [](const Kite::TwoBoneIKChainConfig& chain,
                                    const glm::vec3& origin,
                                    const glm::vec3&,
                                    float,
                                    Kite::FootContactSample& outSample) -> bool {
            outSample.HasHit = true;
            outSample.ContactWorldPoint = glm::vec3(origin.x, (chain.Label == "LeftLeg") ? 0.75f : 0.0f, origin.z);
            outSample.ContactWorldNormal = glm::vec3(0.0f, 1.0f, 0.0f);
            return true;
        };

        ok &= Check(Kite::AnimationIKSolver::SolveFootIK(
                        pose, *rig, evalOrder, glm::mat4(1.0f), tallObstacleTrace, cfg, 1.0f / 60.0f, state),
                    "SolveFootIK succeeds on tall obstacle");
        ok &= Check(state.SmoothedFootOffsetY.size() == 2u &&
                        state.SmoothedFootOffsetY[0] <= cfg.MaxPelvisStepUp + 1e-4f,
                    "Left foot upward IK shift clamped to MaxPelvisStepUp");

        std::vector<glm::mat4> globals;
        pose.ComputeGlobalMatricesWithOrder(*rig, evalOrder, globals);
        const int hipIdx = rig->FindBoneIndex("LeftUpLeg");
        const int kneeIdx = rig->FindBoneIndex("LeftLeg");
        const int ankleIdx = rig->FindBoneIndex("LeftFoot");
        ok &= Check(hipIdx >= 0 && kneeIdx >= 0 && ankleIdx >= 0, "Leg bones present");
        if (hipIdx >= 0 && kneeIdx >= 0 && ankleIdx >= 0) {
            const glm::vec3 hipPos(globals[static_cast<size_t>(hipIdx)][3]);
            const glm::vec3 kneePos(globals[static_cast<size_t>(kneeIdx)][3]);
            const glm::vec3 anklePos(globals[static_cast<size_t>(ankleIdx)][3]);
            const float l1 = glm::length(kneePos - hipPos);
            const float l2 = glm::length(anklePos - kneePos);
            ok &= Check(anklePos.y <= hipPos.y - 0.25f * (l1 + l2),
                        "Solved ankle stays safely below hip clearance on tall step");
        }
        return ok;
    }

    bool TestFootIKHighSwingNoDownwardClamp() {
        std::cout << "[Test] Foot IK does not pull high-swinging foot downward on flat ground...\n";
        bool ok = true;

        auto rig = BuildHumanoidLegRig(false);
        std::vector<size_t> evalOrder;
        ok &= Check(rig->BuildEvaluationOrder(evalOrder), "Build evaluation order for high-swing FootIK test");

        Kite::AnimationPose pose;
        pose.Resize(rig->GetBoneCount());
        pose.InitFromSkeletonBindPose(*rig);

        const int lHipIdx = rig->FindBoneIndex("LeftUpLeg");
        const int lKneeIdx = rig->FindBoneIndex("LeftLeg");
        const int lAnkleIdx = rig->FindBoneIndex("LeftFoot");
        ok &= Check(lHipIdx >= 0 && lKneeIdx >= 0 && lAnkleIdx >= 0, "Left leg bones present");
        if (!ok) return false;

        // Tuck LeftLeg like a jogging backswing so hip.y - ankle.y (~0.194m) < 0.28f * (l1 + l2) = 0.224m.
        pose.Transforms[static_cast<size_t>(lHipIdx)].Rotation =
            glm::angleAxis(glm::radians(-10.0f), glm::vec3(1.0f, 0.0f, 0.0f));
        pose.Transforms[static_cast<size_t>(lKneeIdx)].Rotation =
            glm::angleAxis(glm::radians(130.0f), glm::vec3(1.0f, 0.0f, 0.0f));

        const glm::quat origHipRot = pose.Transforms[static_cast<size_t>(lHipIdx)].Rotation;
        const glm::quat origKneeRot = pose.Transforms[static_cast<size_t>(lKneeIdx)].Rotation;

        std::vector<glm::mat4> beforeGlobals;
        pose.ComputeGlobalMatricesWithOrder(*rig, evalOrder, beforeGlobals);
        const float hipBeforeY = beforeGlobals[static_cast<size_t>(lHipIdx)][3].y;
        const float ankleBeforeY = beforeGlobals[static_cast<size_t>(lAnkleIdx)][3].y;
        ok &= Check((hipBeforeY - ankleBeforeY) < 0.22f,
                    "Precondition: tucked swinging ankle is inside 0.28*(l1+l2) hip clearance");

        Kite::FootIKConfig cfg = MakeFootIKConfig();
        Kite::FootIKRuntimeState state;
        auto flatDownTrace = [](const Kite::TwoBoneIKChainConfig&,
                                const glm::vec3& origin,
                                const glm::vec3&,
                                float,
                                Kite::FootContactSample& outSample) -> bool {
            outSample.HasHit = true;
            outSample.ContactWorldPoint = glm::vec3(origin.x, -0.02f, origin.z);
            outSample.ContactWorldNormal = glm::vec3(0.0f, 1.0f, 0.0f);
            return true;
        };

        ok &= Check(Kite::AnimationIKSolver::SolveFootIK(
                        pose, *rig, evalOrder, glm::mat4(1.0f), flatDownTrace, cfg, 1.0f / 60.0f, state),
                    "SolveFootIK succeeds on flat ground with high swinging foot");

        const float hipAngleDiff = 2.0f * std::acos(std::clamp(std::abs(glm::dot(
            origHipRot, pose.Transforms[static_cast<size_t>(lHipIdx)].Rotation)), 0.0f, 1.0f));
        const float kneeAngleDiff = 2.0f * std::acos(std::clamp(std::abs(glm::dot(
            origKneeRot, pose.Transforms[static_cast<size_t>(lKneeIdx)].Rotation)), 0.0f, 1.0f));
        ok &= Check(hipAngleDiff < 1e-4f && kneeAngleDiff < 1e-4f,
                    "FootIK must not pull a high-swinging foot downward when desired shift <= pelvis shift");

        return ok;
    }

    bool TestClipKTDCSidecarCacheAndParity() {
        std::cout << "[Test] Clip KTDC sidecar cache creation, hit parity, and invalidation...\n";
        bool ok = true;

        const std::filesystem::path tempRoot = std::filesystem::temp_directory_path() / "kite_m29c_ktdc_cache_test";
        const std::filesystem::path contentDir = tempRoot / "Content";
        const std::filesystem::path cacheDir = tempRoot / "Intermediate" / "AnimCache";
        std::error_code ec;
        std::filesystem::remove_all(tempRoot, ec);
        std::filesystem::create_directories(contentDir, ec);

        const std::filesystem::path prevAssetDir = Kite::FileSystem::GetAssetDirectory();
        struct RestoreGuard {
            std::filesystem::path PrevDir;
            std::filesystem::path RootDir;
            ~RestoreGuard() {
                Kite::AnimationResourceCache::Get().Clear();
                Kite::FileSystem::SetAssetDirectory(PrevDir);
                std::error_code e;
                std::filesystem::remove_all(RootDir, e);
            }
        } guard{ prevAssetDir, tempRoot };

        Kite::FileSystem::SetAssetDirectory(contentDir);
        Kite::AnimationResourceCache::Get().Clear();

        auto rig = BuildHumanoidLegRig(false);
        const std::string rigSig = Kite::SkeletonDefinition::ComputeSignature(rig->GetBones());
        Kite::SkeletonDefinition skelDef;
        skelDef.Id = "skel-ktdc-test";
        skelDef.Name = "KTDCTestRig";
        skelDef.CompatibilitySignature = rigSig;
        skelDef.Bones = rig->GetBones();
        const std::filesystem::path rigPath = contentDir / "Rig.kiteasset";
        ok &= Check(Kite::AnimationAssetCodec::SaveSkeleton(rigPath.string(), skelDef), "SaveSkeleton succeeds");

        auto writeClip = [&](const std::filesystem::path& path, float duration, float rotDeg) {
            Kite::AnimationClipDefinition clipDef;
            clipDef.Id = "clip-ktdc-test";
            clipDef.Name = "KTDCTestClip";
            clipDef.SkeletonRef = "Rig.kiteasset";
            clipDef.CompatibilitySignature = rigSig;
            clipDef.Duration = duration;
            clipDef.FrameRate = 30.0f;

            const std::string targetBone = rig->GetBones()[0].Name;
            Kite::AnimationChannel ch;
            ch.BoneName = targetBone;
            ch.BoneIndex = 0;
            const glm::quat q0 = glm::angleAxis(glm::radians(0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
            const glm::quat q1 = glm::angleAxis(glm::radians(rotDeg), glm::vec3(0.0f, 1.0f, 0.0f));
            ch.Positions = { { 0.0f, glm::vec3(0.0f, 1.0f, 0.0f) }, { duration, glm::vec3(0.0f, 1.15f, 0.2f) } };
            ch.Rotations = { { 0.0f, q0 }, { duration, q1 } };
            ch.Scales = { { 0.0f, glm::vec3(1.0f) }, { duration, glm::vec3(1.0f) } };
            clipDef.Channels.push_back(ch);

            Kite::AnimationFloatCurve curve;
            curve.Id = "curve-dist";
            curve.Name = "Distance";
            curve.Interpolation = Kite::AnimationInterpolation::Linear;
            curve.Keys = { { 0.0f, 0.0f }, { duration, 2.5f } };
            clipDef.Curves.push_back(curve);

            return Kite::AnimationAssetCodec::SaveAnimationClip(path.string(), clipDef);
        };

        const std::filesystem::path clipPath = contentDir / "TestClip.kiteasset";
        ok &= Check(writeClip(clipPath, 1.0f, 45.0f), "Write initial clip .kiteasset succeeds");

        std::string diag;
        auto clip1 = Kite::LoadAnimationClipResource(clipPath.string(), rig, "", &diag);
        if (!clip1) std::cerr << "  clip1 diag: " << diag << "\n";
        ok &= Check(clip1 != nullptr && clip1->HasQuantizedBacking(), "Cold load builds quantized backing clip");
        size_t ktdcCount1 = 0;
        if (std::filesystem::exists(cacheDir, ec)) {
            for (const auto& entry : std::filesystem::directory_iterator(cacheDir, ec)) {
                if (entry.path().extension() == ".ktdc") ++ktdcCount1;
            }
        }
        ok &= Check(ktdcCount1 == 1u, "Cold load creates exactly 1 sidecar .ktdc cache file");

        const int pelvisIdx = 0;
        Kite::AnimationPose pose1;
        if (clip1) {
            ok &= Check(clip1->SamplePose(0.5f, *rig, pose1, false), "SamplePose on cold quantized clip succeeds");
        }
        const auto* curve1 = clip1 ? clip1->FindCurve("Distance") : nullptr;
        ok &= Check(curve1 != nullptr && std::abs(curve1->Evaluate(0.5f) - 1.25f) < 1e-4f,
                    "Quantized clip preserves Distance FloatCurve");

        // Clear memory cache -> must hit sidecar .ktdc on disk
        Kite::AnimationResourceCache::Get().Clear();
        auto clip2 = Kite::LoadAnimationClipResource(clipPath.string(), rig, "", &diag);
        if (!clip2) std::cerr << "  clip2 diag: " << diag << "\n";
        ok &= Check(clip2 != nullptr && clip2->HasQuantizedBacking(), "Warm disk load returns quantized clip");
        Kite::AnimationPose pose2;
        if (clip2 && clip1 && pelvisIdx >= 0) {
            ok &= Check(clip2->SamplePose(0.5f, *rig, pose2, false), "SamplePose on warm cached clip succeeds");
            const float posErr = glm::length(pose1.Transforms[static_cast<size_t>(pelvisIdx)].Translation -
                                             pose2.Transforms[static_cast<size_t>(pelvisIdx)].Translation);
            const float rotDot = std::abs(glm::dot(pose1.Transforms[static_cast<size_t>(pelvisIdx)].Rotation,
                                                   pose2.Transforms[static_cast<size_t>(pelvisIdx)].Rotation));
            ok &= Check(posErr < 1e-5f && rotDot > 0.999999f, "Warm .ktdc cache hit matches cold clip pose bit-closely");
        }

        // Modify source clip -> revision changes -> cache invalidates & regenerates new clip
        ok &= Check(writeClip(clipPath, 1.4f, 110.0f), "Overwrite modified clip .kiteasset succeeds");
        Kite::AnimationResourceCache::Get().Clear();
        auto clip3 = Kite::LoadAnimationClipResource(clipPath.string(), rig, "", &diag);
        if (!clip3) std::cerr << "  clip3 diag: " << diag << "\n";
        ok &= Check(clip3 != nullptr && std::abs(clip3->GetDuration() - 1.4f) < 1e-4f,
                    "Modified source clip invalidates cache and loads updated duration");
        Kite::AnimationPose pose3;
        if (clip3 && pelvisIdx >= 0) {
            ok &= Check(clip3->SamplePose(1.4f, *rig, pose3, false), "SamplePose on invalidated clip succeeds");
            const glm::quat expected = glm::angleAxis(glm::radians(110.0f), glm::vec3(0.0f, 1.0f, 0.0f));
            const float rotDot = std::abs(glm::dot(expected, pose3.Transforms[static_cast<size_t>(pelvisIdx)].Rotation));
            ok &= Check(rotDot > 0.999f, "Invalidated clip reflects new rotation angle");
        }

        return ok;
    }

} // namespace

int main() {
    bool allPassed = true;
    allPassed &= TestCompiledControllerModularity();
    allPassed &= TestBoneSocketCachingAndInvalidation();
    allPassed &= TestParallelFootIKParityAndNullFallback();
    allPassed &= TestFootIKHighStepClamping();
    allPassed &= TestFootIKHighSwingNoDownwardClamp();
    allPassed &= TestClipKTDCSidecarCacheAndParity();

    if (!allPassed) {
        std::cerr << "KiteM29CAnimationModularityAndIKTests: FAILED\n";
        return 1;
    }
    std::cout << "KiteM29CAnimationModularityAndIKTests: ALL PASSED\n";
    return 0;
}
