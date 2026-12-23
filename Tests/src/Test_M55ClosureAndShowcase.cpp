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
#include <Kite/PhysicsComponents.hpp>
#include <Kite/PhysicsScene.hpp>
#include <Kite/PhysicsEngine.hpp>
#include <Kite/AnimationComponents.hpp>
#include <Kite/SceneAnimationSystem.hpp>
#include <Kite/SceneSerializer.hpp>
#include <Kite/Skeleton.hpp>
#include <Kite/AnimationClip.hpp>
#include <Kite/AnimationDefinition.hpp>
#include <Kite/AnimationAssetCodec.hpp>
#include <Kite/AnimationMontage.hpp>
#include <Kite/AnimationResources.hpp>
#include <Kite/AnimationStateMachine.hpp>
#include <Kite/CompiledControllerProgram.hpp>
#include <Kite/Animator.hpp>
#include <Kite/RigGraph.hpp>
#include <Kite/MontageCooker.hpp>
#include <Kite/RigGraphCooker.hpp>
#include <Kite/ProjectCooker.hpp>
#include <Kite/AssetLinter.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/JobSystem.hpp>
#include <Kite/SkeletalMesh.hpp>
#include <Kite/SkeletalMorphTargets.hpp>
#include <Kite/SectionedBinaryContainer.hpp>

#ifdef KITE_TEST_HAS_EDITOR_UI
#include <Kite/AnimationStudioPanel.hpp>
#include <Kite/ControlRigStudioPanel.hpp>
#endif

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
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

    struct ScopedTempDir {
        std::filesystem::path Root;
        explicit ScopedTempDir(const std::string& prefix) {
            const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
            Root = std::filesystem::temp_directory_path() / "KiteEngineM55Tests" / (prefix + "_" + std::to_string(stamp));
            std::filesystem::create_directories(Root);
        }
        ~ScopedTempDir() {
            std::error_code ec;
            std::filesystem::remove_all(Root, ec);
        }
    };

    bool WriteProjectYamlFile(const std::filesystem::path& path,
                              const std::string& name,
                              const std::string& startScene,
                              const std::string& assetDir,
                              const std::vector<std::string>& additionalRootAssets = {}) {
        std::ofstream ofs(path);
        if (!ofs.is_open()) return false;
        ofs << "Project:\n"
            << "  SchemaVersion: 2\n"
            << "  Name: " << name << "\n"
            << "  StartScene: " << startScene << "\n"
            << "  AssetDirectory: " << assetDir << "\n";
        if (!additionalRootAssets.empty()) {
            ofs << "  AdditionalRootAssets:\n";
            for (const auto& a : additionalRootAssets) {
                ofs << "    - " << a << "\n";
            }
        }
        return ofs.good();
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

    Kite::SkeletonDefinition MakeHumanoidRigDef(const std::string& name) {
        Kite::SkeletonDefinition def;
        def.SchemaVersion = 1u;
        def.Id = Kite::GenerateAnimationId();
        def.Name = name;
        def.Bones = {
            MakeBone("Root", -1, glm::vec3(0.0f, 0.0f, 0.0f)),
            MakeBone("Hips", 0, glm::vec3(0.0f, 0.95f, 0.0f)),
            MakeBone("Spine", 1, glm::vec3(0.0f, 0.30f, 0.0f)),
            MakeBone("Head", 2, glm::vec3(0.0f, 0.28f, 0.0f)),
            MakeBone("UpperArmR", 2, glm::vec3(0.20f, 0.20f, 0.0f)),
            MakeBone("ForearmR", 4, glm::vec3(0.28f, 0.0f, 0.0f)),
            MakeBone("TwistR", 5, glm::vec3(0.14f, 0.0f, 0.0f)),
            MakeBone("HandR", 5, glm::vec3(0.26f, 0.0f, 0.0f)),
            MakeBone("LeftFoot", 1, glm::vec3(-0.12f, -0.90f, 0.0f)),
            MakeBone("RightFoot", 1, glm::vec3(0.12f, -0.90f, 0.0f)),
            MakeBone("Hair0", 3, glm::vec3(0.0f, 0.10f, -0.10f)),
            MakeBone("Hair1", 10, glm::vec3(0.0f, 0.0f, -0.20f))
        };
        const size_t n = def.Bones.size();
        std::vector<glm::mat4> globals(n, glm::mat4(1.0f));
        for (size_t i = 0; i < n; ++i) {
            const int pid = def.Bones[i].ParentID;
            globals[i] = (pid >= 0) ? (globals[static_cast<size_t>(pid)] * def.Bones[i].LocalTransform)
                                    : def.Bones[i].LocalTransform;
            def.Bones[i].InverseBindMatrix = glm::inverse(globals[i]);
        }
        def.CompatibilitySignature = Kite::SkeletonDefinition::ComputeSignature(def.Bones);
        return def;
    }

    Kite::AnimationClipDefinition MakeHumanoidClipDef(const std::string& name,
                                                      const Kite::SkeletonDefinition& rigDef,
                                                      const glm::vec3& velocityXZ,
                                                      float duration,
                                                      bool withSyncMarkers,
                                                      bool withWarpWindow = false,
                                                      const std::string& skelRef = "") {
        Kite::AnimationClipDefinition def;
        def.SchemaVersion = 1u;
        def.Id = Kite::GenerateAnimationId();
        def.Name = name;
        def.SkeletonRef = skelRef;
        def.CompatibilitySignature = rigDef.CompatibilitySignature;
        def.Duration = duration;
        def.FrameRate = 30.0f;
        def.RootMotion.Mode = Kite::RootMotionMode::RootBone;
        def.RootMotion.LocomotionBone = "Root";
        def.RootMotion.ExtractTranslationX = true;
        def.RootMotion.ExtractTranslationZ = true;
        def.RootMotion.ExtractYaw = true;

        auto makeCh = [&](const std::string& boneName) {
            Kite::AnimationChannel ch;
            ch.BoneName = boneName;
            for (size_t i = 0; i < rigDef.Bones.size(); ++i) {
                if (rigDef.Bones[i].Name == boneName) {
                    ch.BoneIndex = static_cast<int>(i);
                    break;
                }
            }
            return ch;
        };

        const uint32_t frameCount = static_cast<uint32_t>(std::round(duration * 30.0f)) + 1u;
        Kite::AnimationChannel rootCh = makeCh("Root");
        Kite::AnimationChannel hipsCh = makeCh("Hips");
        Kite::AnimationChannel handRCh = makeCh("HandR");

        for (uint32_t f = 0; f < frameCount; ++f) {
            const float t = duration * static_cast<float>(f) / static_cast<float>(std::max(1u, frameCount - 1u));
            const float phase = (duration > 0.0f) ? (t / duration) : 0.0f;
            rootCh.Positions.push_back({ t, velocityXZ * t, glm::vec4(0.0f), glm::vec4(0.0f) });
            rootCh.Rotations.push_back({ t, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec4(0.0f), glm::vec4(0.0f) });
            hipsCh.Positions.push_back({ t, glm::vec3(0.0f, 0.95f + 0.02f * std::sin(phase * 6.2831853f), 0.0f), glm::vec4(0.0f), glm::vec4(0.0f) });
            handRCh.Rotations.push_back({ t, glm::angleAxis(0.6f * std::sin(phase * 6.2831853f), glm::vec3(1.0f, 0.0f, 0.0f)),
                                          glm::vec4(0.0f), glm::vec4(0.0f) });
        }
        def.Channels.push_back(std::move(rootCh));
        def.Channels.push_back(std::move(hipsCh));
        def.Channels.push_back(std::move(handRCh));

        if (withSyncMarkers) {
            def.SyncMarkers.push_back({ Kite::GenerateAnimationId(), "LeftFoot", 0.0f });
            def.SyncMarkers.push_back({ Kite::GenerateAnimationId(), "RightFoot", duration * 0.5f });
        }
        if (withWarpWindow) {
            Kite::MotionWarpWindowDefinition mw;
            mw.Id = "mw_strike";
            mw.WindowName = "StrikeWarp";
            mw.WarpTargetName = "StrikePoint";
            mw.StartTime = 0.0f;
            mw.EndTime = duration * 0.6f;
            mw.WarpTranslation = true;
            mw.WarpRotation = true;
            def.MotionWarpWindows.push_back(mw);
        }
        return def;
    }

    std::shared_ptr<Kite::AnimationClip> BuildRuntimeClip(const Kite::AnimationClipDefinition& def,
                                                          const Kite::Skeleton& rig) {
        auto clip = std::make_shared<Kite::AnimationClip>(def.Name, def.Duration, def.FrameRate);
        for (const auto& ch : def.Channels) {
            clip->AddChannel(ch);
        }
        clip->SetEvents(def.Events);
        clip->SetSyncMarkers(def.SyncMarkers);
        clip->SetMotionWarpWindows(def.MotionWarpWindows);
        clip->SetRootMotion(def.RootMotion);
        clip->RebuildDerivedData();
        (void)rig;
        return clip;
    }

    bool SaveMinimalSkeletalMesh(const std::filesystem::path& geomPath,
                                 const std::filesystem::path& meshPath,
                                 const std::string& skelRel,
                                 const std::string& geomRel,
                                 const std::shared_ptr<Kite::Skeleton>& rig,
                                 const std::string& sig) {
        Kite::SkeletalMeshData geomData;
        geomData.Vertices.resize(3);
        geomData.Vertices[0].Position = { 0.0f, 0.0f, 0.0f };
        geomData.Vertices[1].Position = { 0.5f, 0.0f, 0.0f };
        geomData.Vertices[2].Position = { 0.0f, 0.5f, 0.0f };
        for (auto& v : geomData.Vertices) {
            v.JointIndices[0] = 0u;
            v.JointWeights[0] = 255u;
        }
        geomData.Indices = { 0u, 1u, 2u };
        geomData.SkeletonRef = rig;

        std::vector<uint8_t> geomBytes;
        if (!Kite::AnimationAssetCodec::EncodeGeometryWithLODs(
                geomData, sig, {}, Kite::SkeletalMeshLODProfile{}, false,
                geomBytes, nullptr, nullptr, false, nullptr)) {
            return false;
        }
        {
            std::ofstream ofs(geomPath, std::ios::binary);
            if (!ofs.is_open()) return false;
            ofs.write(reinterpret_cast<const char*>(geomBytes.data()), static_cast<std::streamsize>(geomBytes.size()));
        }

        Kite::SkeletalMeshDefinition skmDef;
        skmDef.SchemaVersion = 1u;
        skmDef.Id = Kite::GenerateAnimationId();
        skmDef.Name = "HeroMesh";
        skmDef.SkeletonRef = skelRel;
        skmDef.GeometryRef = geomRel;
        return Kite::AnimationAssetCodec::SaveSkeletalMesh(meshPath.string(), skmDef);
    }

    bool TestAssetLinterA005ToA008() {
        std::cout << "[M55-E1.2] Running TestAssetLinterA005ToA008...\n";
        bool ok = true;
        ScopedTempDir tmp("LintA005_A008");
        const auto assetsDir = tmp.Root / "assets";
        std::filesystem::create_directories(assetsDir);

        const auto rigDef = MakeHumanoidRigDef("M55LintRig");
        const auto rig = Kite::BuildAnimationSkeleton(rigDef);
        ok &= Check(Kite::AnimationAssetCodec::SaveSkeleton((assetsDir / "Rig.kiteasset").string(), rigDef), "Save Rig");
        ok &= Check(SaveMinimalSkeletalMesh(assetsDir / "Hero.skelgeom", assetsDir / "Hero.kiteasset",
                                            "Rig.kiteasset", "Hero.skelgeom", rig, rigDef.CompatibilitySignature),
                    "Save Hero SkeletalMesh");

        const auto clipA = MakeHumanoidClipDef("WalkA", rigDef, glm::vec3(0.0f, 0.0f, 1.5f), 1.0f, true, false, "Rig.kiteasset");
        const auto clipB = MakeHumanoidClipDef("WalkB", rigDef, glm::vec3(0.0f, 0.0f, 3.0f), 1.0f, true, false, "Rig.kiteasset");
        const auto clipNoMarkers = MakeHumanoidClipDef("RunNoMarkers", rigDef, glm::vec3(0.0f, 0.0f, 4.0f), 1.0f, false, false, "Rig.kiteasset");
        ok &= Check(Kite::AnimationAssetCodec::SaveAnimationClip((assetsDir / "WalkA.kiteasset").string(), clipA), "Save WalkA");
        ok &= Check(Kite::AnimationAssetCodec::SaveAnimationClip((assetsDir / "WalkB.kiteasset").string(), clipB), "Save WalkB");
        ok &= Check(Kite::AnimationAssetCodec::SaveAnimationClip((assetsDir / "RunNoMarkers.kiteasset").string(), clipNoMarkers), "Save RunNoMarkers");

        Kite::AnimationMontageDefinition validMnt;
        validMnt.Id = "mnt_valid";
        validMnt.Name = "ValidMontage";
        validMnt.SkeletonRef = "Rig.kiteasset";
        validMnt.CompatibilitySignature = rigDef.CompatibilitySignature;
        validMnt.ClipRef = "WalkA.kiteasset";
        validMnt.SlotName = "UpperBody";
        validMnt.Sections = {
            { "s0", "Attack1", 0.0f, 0.45f, "Attack2", false, Kite::TransitionBlendMode::Inertialize, 0.05f },
            { "s1", "Attack2", 0.50f, 0.95f, "", false, Kite::TransitionBlendMode::Inertialize, 0.05f }
        };
        validMnt.NotifyStates = {
            { "ns0", "HitboxActive", 0.10f, 0.40f, "Sword", 1.0f, 1, true }
        };
        ok &= Check(Kite::AnimationAssetCodec::SaveAnimationMontage((assetsDir / "ValidMontage.kiteasset").string(), validMnt), "Save ValidMontage");

        Kite::RigGraphDefinition validRg;
        validRg.Id = "rg_valid";
        validRg.Name = "ValidRigGraph";
        validRg.SkeletonRef = "Rig.kiteasset";
        validRg.CompatibilitySignature = rigDef.CompatibilitySignature;
        {
            Kite::RigGraphNodeDefinition tw;
            tw.Id = "twist_0";
            tw.OpCode = Kite::RigGraphOpCode::TwistDistribute;
            tw.PrimaryBone = "TwistR";
            tw.SecondaryBone = "HandR";
            tw.VecB = glm::vec3(1.0f, 0.0f, 0.0f);
            tw.ScalarB = 0.5f;
            validRg.Nodes.push_back(tw);
        }
        ok &= Check(Kite::AnimationAssetCodec::SaveRigGraph((assetsDir / "ValidRig.kiteasset").string(), validRg), "Save ValidRig");

        Kite::AnimatorControllerDefinition validCtrl;
        validCtrl.Id = "ctrl_valid";
        validCtrl.Name = "ValidCtrl";
        validCtrl.SkeletonRef = "Rig.kiteasset";
        validCtrl.CompatibilitySignature = rigDef.CompatibilitySignature;
        validCtrl.Parameters.push_back({ "p_spd", "Speed", Kite::AnimatorParameterType::Float, 1.5f });
        Kite::StateDefinition bsState;
        bsState.Id = "st_bs";
        bsState.Name = "Locomotion";
        bsState.NodeType = Kite::AnimationNodeType::BlendSpace1D;
        bsState.BlendParameterX = "p_spd";
        bsState.SyncGroupName = "LocomotionSync";
        bsState.BlendPoints = {
            { 1.5f, "WalkA.kiteasset", "bp0" },
            { 3.0f, "WalkB.kiteasset", "bp1" }
        };
        validCtrl.States.push_back(bsState);
        validCtrl.EntryStateId = bsState.Id;
        Kite::AnimLayerInterfaceDefinition iface;
        iface.Id = "iface_upper";
        iface.InterfaceName = "CombatInterface";
        iface.Slots.push_back({ "slot_wpn", "WeaponSlot", "CombatInterface", { "Speed" }, 255 });
        validCtrl.LayerInterfaces.push_back(iface);
        validCtrl.PoseGraphNodes.push_back({ "pg_slot", "MontageSlot", "EvaluateSlot", "ValidMontage.kiteasset", glm::vec2(0.0f), 255, "", "UpperBody" });
        validCtrl.PoseGraphNodes.push_back({ "pg_link", "LinkedWeapon", "InvokeLinkedLayer", "WeaponSlot", glm::vec2(0.0f), 255, "", "CombatInterface" });
        validCtrl.PoseGraphNodes.push_back({ "pg_rig", "PostRig", "ExecuteRigGraph", "ValidRig.kiteasset", glm::vec2(0.0f), 255, "", "" });
        ok &= Check(Kite::AnimationAssetCodec::SaveAnimatorController((assetsDir / "ValidCtrl.kiteasset").string(), validCtrl), "Save ValidCtrl");

        {
            std::ofstream ofs(assetsDir / "Start.kitescene");
            ofs << "Scene: M55LintScene\nEntities:\n"
                << "  - Entity: 10\n"
                << "    TagComponent:\n      Tag: Hero\n"
                << "    TransformComponent:\n      Translation: [0, 0, 0]\n      Rotation: [1, 0, 0, 0]\n      Scale: [1, 1, 1]\n"
                << "    SkeletalMeshComponent:\n      AssetPath: Hero.kiteasset\n"
                << "    AnimatorComponent:\n      ControllerPath: ValidCtrl.kiteasset\n";
        }
        const auto projPath = tmp.Root / "Project.kiteproj";
        ok &= Check(WriteProjectYamlFile(projPath, "LintM55", "Start.kitescene", "assets"), "Save Project.kiteproj");

        auto hasDiag = [](const Kite::AssetLintReport& r, Kite::CookGraphDiagnosticSeverity sev, const char* code) {
            for (const auto& d : r.Diagnostics) {
                if (d.Severity == sev && d.Code == code) return true;
            }
            return false;
        };

        // Clean baseline: 0 A005-A008 errors or warnings.
        {
            const auto rep = Kite::AssetLinter::LintProject(projPath);
            if (!rep.Passed()) {
                for (const auto& d : rep.Diagnostics) {
                    std::cerr << "  [M55 clean diag] code=" << d.Code << " file=" << d.SourcePath << " msg=" << d.Message << "\n";
                }
            }
            ok &= Check(rep.Passed(), "Clean M55 project passes AssetLinter");
            ok &= Check(!hasDiag(rep, Kite::CookGraphDiagnosticSeverity::Error, "A005") &&
                        !hasDiag(rep, Kite::CookGraphDiagnosticSeverity::Error, "A006") &&
                        !hasDiag(rep, Kite::CookGraphDiagnosticSeverity::Error, "A007") &&
                        !hasDiag(rep, Kite::CookGraphDiagnosticSeverity::Warning, "A008"),
                        "Clean M55 project emits 0 A005-A008 diagnostics");
        }

        // Negative A005: Montage section out of clip bounds & overlapping section (written directly to bypass Save guard).
        {
            const std::string badMntText =
                "AnimationMontage {\n"
                "    version: 1\n"
                "    id: \"mnt_bad\"\n"
                "    name: \"BadMontage\"\n"
                "    skeletonRef: \"Rig.kiteasset\"\n"
                "    clipRef: \"WalkA.kiteasset\"\n"
                "    slotName: \"UpperBody\"\n"
                "    blendInSeconds: 0.05\n"
                "    blendOutSeconds: 0.05\n"
                "    blendMode: \"Inertialize\"\n"
                "    playRate: 1.0\n"
                "    Section {\n"
                "        id: \"s0\"\n"
                "        name: \"BadA\"\n"
                "        startTime: 0.0\n"
                "        endTime: 1.50\n"
                "        nextSection: \"MissingNext\"\n"
                "    }\n"
                "    Section {\n"
                "        id: \"s1\"\n"
                "        name: \"BadB\"\n"
                "        startTime: 0.40\n"
                "        endTime: 0.90\n"
                "    }\n"
                "    NotifyState {\n"
                "        id: \"ns0\"\n"
                "        notifyName: \"LateHit\"\n"
                "        startTime: 0.80\n"
                "        endTime: 1.80\n"
                "    }\n"
                "}\n";
            Kite::FileSystem::WriteIdentifiedTextFile((assetsDir / "ValidMontage.kiteasset").string(), badMntText);
            const auto rep = Kite::AssetLinter::LintProject(projPath);
            ok &= Check(hasDiag(rep, Kite::CookGraphDiagnosticSeverity::Error, "A005"), "Over-duration/overlapping Montage emits Error A005");
            Kite::AnimationAssetCodec::SaveAnimationMontage((assetsDir / "ValidMontage.kiteasset").string(), validMnt);
        }

        // Negative A006: Undeclared ExpectedParameter + undeclared InvokeLinkedLayer slot.
        {
            auto badCtrl = validCtrl;
            badCtrl.LayerInterfaces[0].Slots[0].ExpectedParameters.push_back("MissingParam");
            badCtrl.PoseGraphNodes[1].CacheName = "UndeclaredSlot";
            badCtrl.PoseGraphNodes[1].TargetRef = "UndeclaredSlot";
            Kite::AnimationAssetCodec::SaveAnimatorController((assetsDir / "ValidCtrl.kiteasset").string(), badCtrl);
            const auto rep = Kite::AssetLinter::LintProject(projPath);
            ok &= Check(hasDiag(rep, Kite::CookGraphDiagnosticSeverity::Error, "A006"), "Invalid LayerInterface ExpectedParameter / slot emits Error A006");
            Kite::AnimationAssetCodec::SaveAnimatorController((assetsDir / "ValidCtrl.kiteasset").string(), validCtrl);
        }

        // Negative A007: RigGraph cycle & unknown bone (authored directly to bypass Validate guard on save).
        {
            const std::string badRigText =
                "AnimationRigGraph {\n"
                "    version: 1\n"
                "    id: \"rg_bad\"\n"
                "    name: \"BadRigGraph\"\n"
                "    skeletonRef: \"Rig.kiteasset\"\n"
                "    RigNode {\n"
                "        id: \"n1\"\n"
                "        opCode: \"GetBoneLocal\"\n"
                "        primaryBone: \"MissingBoneXYZ\"\n"
                "        inputCount: 1\n"
                "        input_0: \"n2\"\n"
                "    }\n"
                "    RigNode {\n"
                "        id: \"n2\"\n"
                "        opCode: \"MathScalar\"\n"
                "        inputCount: 1\n"
                "        input_0: \"n1\"\n"
                "    }\n"
                "}\n";
            Kite::FileSystem::WriteIdentifiedTextFile((assetsDir / "ValidRig.kiteasset").string(), badRigText);
            const auto rep = Kite::AssetLinter::LintProject(projPath);
            ok &= Check(hasDiag(rep, Kite::CookGraphDiagnosticSeverity::Error, "A007"), "Cyclic / missing-bone RigGraph emits Error A007");
        }

        // Warning A008: >512 nodes in RigGraph + SyncGroup BlendSpace mixing marker-bearing & markerless clips.
        {
            Kite::RigGraphDefinition largeRg = validRg;
            for (int i = 0; i < 515; ++i) {
                Kite::RigGraphNodeDefinition mathNode;
                mathNode.Id = "m_" + std::to_string(i);
                mathNode.OpCode = Kite::RigGraphOpCode::MathScalar;
                mathNode.MathOp = Kite::RigMathSubOp::Add;
                mathNode.ScalarA = 1.0f;
                mathNode.ScalarB = 0.0f;
                largeRg.Nodes.push_back(mathNode);
            }
            Kite::AnimationAssetCodec::SaveRigGraph((assetsDir / "ValidRig.kiteasset").string(), largeRg);

            auto warnCtrl = validCtrl;
            warnCtrl.States[0].BlendPoints[1].ClipRef = "RunNoMarkers.kiteasset";
            Kite::AnimationAssetCodec::SaveAnimatorController((assetsDir / "ValidCtrl.kiteasset").string(), warnCtrl);

            const auto rep = Kite::AssetLinter::LintProject(projPath);
            ok &= Check(hasDiag(rep, Kite::CookGraphDiagnosticSeverity::Warning, "A008"),
                        ">512 RigGraph nodes / SyncGroup marker mismatch emits Warning A008");
        }

        return ok;
    }

    bool TestProjectCookerMntgAndRiggStrictVFS() {
        std::cout << "[M55-E1.2] Running TestProjectCookerMntgAndRiggStrictVFS...\n";
        bool ok = true;
        ScopedTempDir tmp("CookMntgRigg");
        const auto assetsDir = tmp.Root / "assets";
        std::filesystem::create_directories(assetsDir);

        const auto rigDef = MakeHumanoidRigDef("CookRig");
        const auto rig = Kite::BuildAnimationSkeleton(rigDef);
        ok &= Check(Kite::AnimationAssetCodec::SaveSkeleton((assetsDir / "Rig.kiteasset").string(), rigDef), "Save CookRig");
        ok &= Check(SaveMinimalSkeletalMesh(assetsDir / "Hero.skelgeom", assetsDir / "Hero.kiteasset",
                                            "Rig.kiteasset", "Hero.skelgeom", rig, rigDef.CompatibilitySignature),
                    "Save Cook Hero mesh");
        const auto clipDef = MakeHumanoidClipDef("ComboClip", rigDef, glm::vec3(0.0f, 0.0f, 2.0f), 1.2f, true, true, "Rig.kiteasset");
        ok &= Check(Kite::AnimationAssetCodec::SaveAnimationClip((assetsDir / "ComboClip.kiteasset").string(), clipDef), "Save ComboClip");

        Kite::AnimationMontageDefinition mntDef;
        mntDef.Id = "mnt_cook";
        mntDef.Name = "CookMontage";
        mntDef.SkeletonRef = "Rig.kiteasset";
        mntDef.CompatibilitySignature = rigDef.CompatibilitySignature;
        mntDef.ClipRef = "ComboClip.kiteasset";
        mntDef.SlotName = "UpperBody";
        mntDef.Sections = { { "s0", "Slash1", 0.0f, 0.8f, "", false, Kite::TransitionBlendMode::Inertialize, 0.06f } };
        mntDef.NotifyStates = { { "ns0", "HitboxActive", 0.2f, 0.6f, "Blade", 1.0f, 7, true } };
        ok &= Check(Kite::AnimationAssetCodec::SaveAnimationMontage((assetsDir / "AttackMontage.kiteasset").string(), mntDef),
                    "Save AttackMontage");

        Kite::RigGraphDefinition rgDef;
        rgDef.Id = "rg_cook";
        rgDef.Name = "CookRigGraph";
        rgDef.SkeletonRef = "Rig.kiteasset";
        rgDef.CompatibilitySignature = rigDef.CompatibilitySignature;
        {
            Kite::RigGraphNodeDefinition tw;
            tw.Id = "tw_0";
            tw.OpCode = Kite::RigGraphOpCode::TwistDistribute;
            tw.PrimaryBone = "TwistR";
            tw.SecondaryBone = "HandR";
            tw.VecB = glm::vec3(1.0f, 0.0f, 0.0f);
            tw.ScalarB = 0.5f;
            rgDef.Nodes.push_back(tw);
        }
        ok &= Check(Kite::AnimationAssetCodec::SaveRigGraph((assetsDir / "HeroRig.kiteasset").string(), rgDef), "Save HeroRig");

        Kite::AnimatorControllerDefinition ctrlDef;
        ctrlDef.Id = "ctrl_cook";
        ctrlDef.Name = "CookCtrl";
        ctrlDef.SkeletonRef = "Rig.kiteasset";
        ctrlDef.CompatibilitySignature = rigDef.CompatibilitySignature;
        Kite::StateDefinition st{ "st0", "Idle", Kite::AnimationNodeType::Clip, "ComboClip.kiteasset" };
        ctrlDef.States.push_back(st);
        ctrlDef.EntryStateId = st.Id;
        ctrlDef.PoseGraphNodes.push_back({ "pg_slot", "Upper", "EvaluateSlot", "AttackMontage.kiteasset", glm::vec2(0.0f), 255, "", "UpperBody" });
        ctrlDef.PoseGraphNodes.push_back({ "pg_rg", "PostRig", "ExecuteRigGraph", "HeroRig.kiteasset", glm::vec2(0.0f), 255, "", "" });
        ok &= Check(Kite::AnimationAssetCodec::SaveAnimatorController((assetsDir / "CookCtrl.kiteasset").string(), ctrlDef), "Save CookCtrl");

        {
            std::ofstream ofs(assetsDir / "Start.kitescene");
            ofs << "Scene: CookM55Scene\nEntities:\n"
                << "  - Entity: 20\n"
                << "    TagComponent:\n      Tag: CookHero\n"
                << "    TransformComponent:\n      Translation: [0, 0, 0]\n      Rotation: [1, 0, 0, 0]\n      Scale: [1, 1, 1]\n"
                << "    SkeletalMeshComponent:\n      AssetPath: Hero.kiteasset\n"
                << "    AnimatorComponent:\n      ControllerPath: CookCtrl.kiteasset\n";
        }
        const auto projPath = tmp.Root / "Project.kiteproj";
        ok &= Check(WriteProjectYamlFile(projPath, "CookM55", "Start.kitescene", "assets"), "Save Cook Project.kiteproj");

        Kite::CookSettings cs{};
        cs.ProjectPath = projPath;
        cs.AssetDirectory = assetsDir;
        cs.OutputDirectory = tmp.Root / "export";
        cs.CopyExecutables = false;
        cs.IncludeShaders = false;
        cs.PrewarmShaders = false;
        cs.CookPhysicsShapes = false;
        cs.CookNavMeshes = false;
        cs.CookTextures = false;
        cs.RunAssetLintPreflight = true;
        cs.VerifyStagedPackageIntegrity = true;
        cs.VerifyStagedRuntimeContent = false;
        cs.ValidatePluginDocument = [](const std::filesystem::path&, std::string&) { return true; };

        const Kite::CookResult cookRes = Kite::ProjectCooker::CookProject(cs);
        ok &= Check(cookRes.Success, ("ProjectCooker cooks MNTG + RIGG scene: " + cookRes.ErrorMessage).c_str());

        if (cookRes.Success) {
            const bool mounted = Kite::FileSystem::MountPackage(cookRes.PackagePath);
            ok &= Check(mounted, "Mount cooked KTPK package");
            if (mounted) {
                Kite::FileSystem::SetStrictPackageMode(true);
                const std::vector<uint8_t> mntBytes = Kite::FileSystem::ReadBinaryFile("AttackMontage.kiteasset");
                const std::vector<uint8_t> rgBytes = Kite::FileSystem::ReadBinaryFile("HeroRig.kiteasset");
                Kite::FileSystem::SetStrictPackageMode(false);
                Kite::FileSystem::UnmountPackage();

                ok &= Check(mntBytes.size() >= 16 && std::string_view(reinterpret_cast<const char*>(mntBytes.data()), 4) == "KTDC",
                            "VFS AttackMontage.kiteasset is cooked KTDC container");
                ok &= Check(rgBytes.size() >= 16 && std::string_view(reinterpret_cast<const char*>(rgBytes.data()), 4) == "KTDC",
                            "VFS HeroRig.kiteasset is cooked KTDC container");

                std::shared_ptr<Kite::CompiledMontage> loadedMnt;
                std::string errMnt;
                ok &= Check(Kite::CompiledMontage::DeserializeFromKTDC(mntBytes, loadedMnt, &errMnt) &&
                            loadedMnt != nullptr && loadedMnt->Sections.size() == 1u && loadedMnt->NotifyStates.size() == 1u,
                            ("Strict VFS KTDC MNTG deserializes cleanly: " + errMnt).c_str());

                std::shared_ptr<Kite::RigGraphProgram> loadedRg;
                std::string errRg;
                ok &= Check(Kite::RigGraphProgram::DeserializeFromKTDC(rgBytes, loadedRg, &errRg) &&
                            loadedRg != nullptr && loadedRg->Ops.size() == 1u &&
                            loadedRg->Ops[0].OpCode == Kite::RigGraphOpCode::TwistDistribute,
                            ("Strict VFS KTDC RIGG deserializes cleanly: " + errRg).c_str());
            }
        }
        return ok;
    }

    bool TestAnimationStudioM55Tools() {
        std::cout << "[M55-E1.2] Running TestAnimationStudioM55Tools...\n";
        bool ok = true;
#ifdef KITE_TEST_HAS_EDITOR_UI
        ScopedTempDir tmp("StudioM55");
        const auto assetsDir = tmp.Root / "assets";
        std::filesystem::create_directories(assetsDir);

        const auto rigDef = MakeHumanoidRigDef("StudioM55Rig");
        const auto clipDef = MakeHumanoidClipDef("StudioClip", rigDef, glm::vec3(0.0f, 0.0f, 1.5f), 1.5f, true, false, "Rig.kiteasset");
        ok &= Check(Kite::AnimationAssetCodec::SaveSkeleton((assetsDir / "Rig.kiteasset").string(), rigDef), "Save studio rig");
        ok &= Check(Kite::AnimationAssetCodec::SaveAnimationClip((assetsDir / "StudioClip.kiteasset").string(), clipDef), "Save studio clip");

        Kite::AnimationStudioPanel panel;
        ok &= Check(panel.OpenAsset(assetsDir / "Rig.kiteasset"), "Studio OpenAsset(Rig.kiteasset)");
        ok &= Check(panel.OpenAsset(assetsDir / "StudioClip.kiteasset"), "Studio OpenAsset(StudioClip.kiteasset)");

        // Clip MotionWarp window authoring
        Kite::MotionWarpWindowDefinition mw;
        mw.Id = "mw_0";
        mw.WindowName = "LedgeWarp";
        mw.WarpTargetName = "LedgeTarget";
        mw.StartTime = 0.2f;
        mw.EndTime = 0.8f;
        std::string err;
        ok &= Check(panel.AddClipMotionWarpWindow(mw, &err), ("Studio AddClipMotionWarpWindow: " + err).c_str());

        // Montage Mode document, Section, NotifyState & drag resize
        panel.NewMontageDocument("ComboMontage");
        panel.SetMode(Kite::AnimationStudioMode::Montage);
        ok &= Check(panel.GetMode() == Kite::AnimationStudioMode::Montage, "NewMontageDocument switches to Montage mode");
        Kite::MontageSectionDefinition sec{ "sec_1", "Slash1", 0.0f, 0.6f, "", false, Kite::TransitionBlendMode::Inertialize, 0.08f };
        ok &= Check(panel.AddMontageSection(sec, &err), ("Studio AddMontageSection: " + err).c_str());
        Kite::AnimationNotifyStateDefinition ns{ "ns_1", "HitboxActive", 0.1f, 0.4f, "Sword", 1.0f, 1, true };
        ok &= Check(panel.AddMontageNotifyState(ns, &err), ("Studio AddMontageNotifyState: " + err).c_str());
        ok &= Check(panel.ResizeMontageNotifyState(0, 0.15f, 0.50f, &err), ("Studio ResizeMontageNotifyState: " + err).c_str());
        ok &= Check(std::abs(panel.MontageDefinition().NotifyStates[0].EndTime - 0.50f) < 1e-4f,
                    "Studio ResizeMontageNotifyState updates NotifyState EndTime");

        // Controller PoseVM Node Insertion
        panel.NewControllerDocument("M55Ctrl");
        ok &= Check(panel.AddControllerPoseGraphNode("EvaluateSlot", "UpperSlot", "UpperBody", &err),
                    ("Studio AddControllerPoseGraphNode(EvaluateSlot): " + err).c_str());
        ok &= Check(panel.AddControllerPoseGraphNode("ExecuteRigGraph", "PostRig", "HeroRig.kiteasset", &err),
                    ("Studio AddControllerPoseGraphNode(ExecuteRigGraph): " + err).c_str());

        // Control Rig authoring, live compilation & 3D gizmos (migrated to ControlRigStudioPanel in M58)
        Kite::ControlRigStudioPanel crPanel;
        ok &= Check(crPanel.SetTargetSkeletonPath(assetsDir / "Rig.kiteasset"), "ControlRig SetTargetSkeletonPath");
        crPanel.NewDocument("HeroPostRig");
        Kite::RigGraphNodeDefinition aim;
        aim.Id = "aim_head";
        aim.OpCode = Kite::RigGraphOpCode::AimConstraint;
        aim.PrimaryBone = "Head";
        aim.TargetName = "LookTarget";
        aim.VecA = glm::vec3(0.0f, 1.7f, 2.0f);
        aim.VecB = glm::vec3(0.0f, 0.0f, 1.0f);
        aim.Weight = 1.0f;
        ok &= Check(crPanel.AddRigGraphNode(aim, &err), ("ControlRig AddRigGraphNode: " + err).c_str());
        ok &= Check(crPanel.CompilePreviewRigGraph(&err) && crPanel.GetCompiledPreviewRigGraph() != nullptr,
                    ("ControlRig CompilePreviewRigGraph: " + err).c_str());

        std::vector<Kite::RenderDebugLine> lines;
        crPanel.SetShowControlGizmos(true);
        crPanel.AppendRigGraphConstraintGizmos(lines);
        ok &= Check(!lines.empty(), "AppendRigGraphConstraintGizmos emits RigGraph constraint gizmos");
#endif
        return ok;
    }

    bool TestM55CrowdBenchmark(int actorCount, int frameCount) {
        std::cout << "[M55-E1.2] Running TestM55CrowdBenchmark (" << actorCount << " actors x " << frameCount << " frames)...\n";
        bool ok = true;

        const auto rigDef = MakeHumanoidRigDef("BenchmarkRig");
        const auto rig = Kite::BuildAnimationSkeleton(rigDef);
        const auto clipA = BuildRuntimeClip(MakeHumanoidClipDef("WalkA", rigDef, glm::vec3(0, 0, 1.5f), 1.0f, true), *rig);
        const auto clipB = BuildRuntimeClip(MakeHumanoidClipDef("WalkB", rigDef, glm::vec3(0, 0, 3.0f), 1.0f, true), *rig);
        const auto overlayClip = BuildRuntimeClip(MakeHumanoidClipDef("WeaponAim", rigDef, glm::vec3(0.0f), 1.0f, false), *rig);
        const auto comboClip = BuildRuntimeClip(MakeHumanoidClipDef("Combo", rigDef, glm::vec3(0, 0, 2.0f), 1.0f, false, true), *rig);

        // 1) M38 Legacy Baseline Crowd
        double m38MsPerFrame = 0.0;
        {
            Kite::AnimatorControllerDefinition m38CtrlDef;
            m38CtrlDef.SchemaVersion = 1u;
            m38CtrlDef.Id = Kite::GenerateAnimationId();
            m38CtrlDef.Name = "M38LegacyCrowdCtrl";
            m38CtrlDef.CompatibilitySignature = rigDef.CompatibilitySignature;
            Kite::StateDefinition st{ "st_walk", "Walk", Kite::AnimationNodeType::Clip, "walkA" };
            m38CtrlDef.States.push_back(st);
            m38CtrlDef.EntryStateId = st.Id;
            std::unordered_map<std::string, std::shared_ptr<const Kite::AnimationClip>> clips{ { "walkA", clipA } };
            auto m38Prog = Kite::CompiledControllerProgram::Compile(m38CtrlDef, rig, clips);
            ok &= Check(m38Prog != nullptr, "Compile M38 legacy benchmark controller");

            auto baseSm = std::make_shared<Kite::AnimationStateMachine>("M38SM");
            baseSm->SetResourceRig(rig);
            baseSm->BindCompiledProgram(m38Prog);

            Kite::Scene scene;
            std::vector<Kite::Entity> entities;
            entities.reserve(static_cast<size_t>(actorCount));
            for (int i = 0; i < actorCount; ++i) {
                auto e = scene.CreateEntity("M38Actor_" + std::to_string(i));
                e.GetComponent<Kite::TransformComponent>().SetTranslationD(glm::dvec3(static_cast<double>(i % 25) * 2.0, 0.0, static_cast<double>(i / 25) * 2.0));
                auto& ac = e.AddComponent<Kite::AnimatorComponent>();
                ac.AnimatorInstance = std::make_shared<Kite::Animator>(rig);
                ac.AnimatorInstance->SetStateMachine(baseSm->Clone());
                ac.Playing = true;
                auto& skm = e.AddComponent<Kite::SkeletalMeshComponent>();
                skm.OverrideMeshSkinningMode = true;
                skm.Skinning = Kite::SkinningMode::LBS;
                entities.push_back(e);
            }
            const auto t0 = std::chrono::high_resolution_clock::now();
            for (int f = 0; f < frameCount; ++f) {
                scene.ExecuteAnimationVFXPhase(Kite::Timestep(1.0f / 60.0f), nullptr);
            }
            const auto t1 = std::chrono::high_resolution_clock::now();
            m38MsPerFrame = std::chrono::duration<double, std::milli>(t1 - t0).count() / static_cast<double>(std::max(1, frameCount));
            std::cout << "[M55 Benchmark] M38 Legacy Baseline (" << actorCount << " actors x " << frameCount
                      << " frames) = " << m38MsPerFrame << " ms/frame\n";
        }

        // 2) Full Active M55 Stack (SyncGroup BlendSpace + EvaluateSlot + InvokeLinkedLayer + ExecuteRigGraph + MotionWarp)
        double m55MsPerFrame = 0.0;
        {
            Kite::RigGraphDefinition rgDef;
            rgDef.Id = "rg_bench";
            rgDef.Name = "BenchRigGraph";
            rgDef.CompatibilitySignature = rigDef.CompatibilitySignature;
            {
                Kite::RigGraphNodeDefinition tw;
                tw.Id = "tw0";
                tw.OpCode = Kite::RigGraphOpCode::TwistDistribute;
                tw.PrimaryBone = "TwistR";
                tw.SecondaryBone = "HandR";
                tw.VecB = glm::vec3(1.0f, 0.0f, 0.0f);
                tw.ScalarB = 0.5f;
                rgDef.Nodes.push_back(tw);
            }
            std::shared_ptr<Kite::RigGraphProgram> rgProg;
            ok &= Check(Kite::RigGraphProgram::Compile(rgDef, *rig, rgProg) && rgProg != nullptr, "Compile M55 benchmark RigGraph");

            Kite::AnimatorControllerDefinition linkDef;
            linkDef.Id = "ctrl_link_bench";
            linkDef.Name = "WeaponLinkedLayer";
            linkDef.ImplementsInterfaceName = "CombatIface";
            linkDef.CompatibilitySignature = rigDef.CompatibilitySignature;
            linkDef.Parameters.push_back({ "p_spd", "Speed", Kite::AnimatorParameterType::Float, 2.0f });
            linkDef.States.push_back({ "st_aim", "Aim", Kite::AnimationNodeType::Clip, "aim" });
            linkDef.EntryStateId = "st_aim";
            std::unordered_map<std::string, std::shared_ptr<const Kite::AnimationClip>> linkClips{ { "aim", overlayClip } };
            auto linkProg = Kite::CompiledControllerProgram::Compile(linkDef, rig, linkClips);
            ok &= Check(linkProg != nullptr, "Compile M55 benchmark LinkedLayer");

            Kite::AnimatorControllerDefinition m55Def;
            m55Def.Id = "ctrl_m55_bench";
            m55Def.Name = "M55FullStackCtrl";
            m55Def.CompatibilitySignature = rigDef.CompatibilitySignature;
            m55Def.Parameters.push_back({ "p_spd", "Speed", Kite::AnimatorParameterType::Float, 2.25f });
            Kite::StateDefinition bsState;
            bsState.Id = "st_bs";
            bsState.Name = "Locomotion";
            bsState.NodeType = Kite::AnimationNodeType::BlendSpace1D;
            bsState.BlendParameterX = "p_spd";
            bsState.SyncGroupName = "LocoGroup";
            bsState.BlendPoints = {
                { 1.5f, "walkA", "bp0" },
                { 3.0f, "walkB", "bp1" }
            };
            m55Def.States.push_back(bsState);
            m55Def.EntryStateId = bsState.Id;
            Kite::AnimLayerInterfaceDefinition iface;
            iface.Id = "if_wpn";
            iface.InterfaceName = "CombatIface";
            iface.Slots.push_back({ "slot_wpn", "WeaponSlot", "CombatIface", { "Speed" }, 255 });
            m55Def.LayerInterfaces.push_back(iface);
            m55Def.PoseGraphNodes.push_back({ "pg_slot", "UpperSlot", "EvaluateSlot", "UpperBody", glm::vec2(0.0f), 255, "", "UpperBody" });
            m55Def.PoseGraphNodes.push_back({ "pg_link", "LinkedWpn", "InvokeLinkedLayer", "WeaponSlot", glm::vec2(0.0f), 255, "", "CombatIface" });
            m55Def.PoseGraphNodes.push_back({ "pg_rig", "PostRig", "ExecuteRigGraph", "rg_bench", glm::vec2(0.0f), 255, "", "" });

            std::unordered_map<std::string, std::shared_ptr<const Kite::AnimationClip>> m55Clips{
                { "walkA", clipA },
                { "walkB", clipB }
            };
            Kite::ControllerCompileExtras extras;
            extras.RigGraphs["rg_bench"] = rgProg;
            auto m55Prog = Kite::CompiledControllerProgram::Compile(m55Def, rig, m55Clips, nullptr, &extras);
            ok &= Check(m55Prog != nullptr, "Compile M55 FullStack controller");

            Kite::AnimationMontageDefinition mntDef;
            mntDef.Id = "mnt_bench";
            mntDef.Name = "BenchMontage";
            mntDef.ClipRef = "combo";
            mntDef.SlotName = "UpperBody";
            mntDef.Sections = { { "s0", "Swing", 0.0f, 0.9f, "", true, Kite::TransitionBlendMode::Inertialize, 0.05f } };
            mntDef.NotifyStates = { { "ns0", "HitboxActive", 0.1f, 0.6f, "Blade", 1.0f, 1, true } };
            std::shared_ptr<Kite::CompiledMontage> montage;
            ok &= Check(Kite::CompiledMontage::BuildFromDefinition(mntDef, *rig, comboClip, montage) && montage != nullptr,
                        "Build benchmark CompiledMontage");

            Kite::Scene scene;
            std::vector<Kite::Entity> entities;
            entities.reserve(static_cast<size_t>(actorCount));
            for (int i = 0; i < actorCount; ++i) {
                auto e = scene.CreateEntity("M55Actor_" + std::to_string(i));
                e.GetComponent<Kite::TransformComponent>().SetTranslationD(glm::dvec3(static_cast<double>(i % 25) * 2.0, 0.0, static_cast<double>(i / 25) * 2.0));
                auto sm = std::make_shared<Kite::AnimationStateMachine>("M55SM");
                sm->SetResourceRig(rig);
                sm->BindCompiledProgram(m55Prog);
                sm->LinkLayerProgram("WeaponSlot", linkProg);
                if (i % 3 == 0) {
                    sm->MontagePlay(montage, "Swing", 1.0f, 0.0f);
                }
                auto& ac = e.AddComponent<Kite::AnimatorComponent>();
                ac.AnimatorInstance = std::make_shared<Kite::Animator>(rig);
                ac.AnimatorInstance->SetStateMachine(std::move(sm));
                ac.Playing = true;

                auto& mw = e.AddComponent<Kite::MotionWarpTargetComponent>();
                mw.SetTarget("StrikePoint", glm::dvec3(static_cast<double>(i % 25) * 2.0, 0.0, static_cast<double>(i / 25) * 2.0 + 3.0));

                auto& skm = e.AddComponent<Kite::SkeletalMeshComponent>();
                skm.OverrideMeshSkinningMode = true;
                skm.Skinning = Kite::SkinningMode::LBS;
                entities.push_back(e);
            }

            // Warm 1 frame to ensure zero steady-state allocations on timed loop.
            scene.ExecuteAnimationVFXPhase(Kite::Timestep(1.0f / 60.0f), nullptr);

            const auto t0 = std::chrono::high_resolution_clock::now();
            for (int f = 0; f < frameCount; ++f) {
                scene.ExecuteAnimationVFXPhase(Kite::Timestep(1.0f / 60.0f), nullptr);
            }
            const auto t1 = std::chrono::high_resolution_clock::now();
            m55MsPerFrame = std::chrono::duration<double, std::milli>(t1 - t0).count() / static_cast<double>(std::max(1, frameCount));
            std::cout << "[M55 Benchmark] Active M55 Stack (" << actorCount << " actors x " << frameCount
                      << " frames) = " << m55MsPerFrame << " ms/frame\n";

            bool matricesOk = true;
            for (int i = 0; i < actorCount; ++i) {
                const auto& mats = entities[static_cast<size_t>(i)].GetComponent<Kite::AnimatorComponent>().AnimatorInstance->GetSkinningMatrices();
                if (mats.size() != rig->GetBoneCount() || !std::isfinite(mats[0][3].x) || !std::isfinite(mats[6][3].y)) {
                    matricesOk = false;
                    break;
                }
            }
            ok &= Check(matricesOk, "All M55 crowd actors produce finite 12-bone skinning palettes");
        }
        return ok;
    }

    bool TestIslandMapHumanoidShowcase() {
        std::cout << "[M55-E1.2] Running TestIslandMapHumanoidShowcase...\n";
        bool ok = true;

        const std::filesystem::path islandScenePath =
            std::filesystem::path(KITE_SOURCE_DIR) / "Samples/Sandbox/Content/scenes/Island_Map.kitescene";
        if (!std::filesystem::is_regular_file(islandScenePath)) {
            std::cout << "  Island_Map.kitescene not found at " << islandScenePath.string() << " — skipping showcase scene load.\n";
            return true;
        }

        const bool physInitHere = !Kite::PhysicsEngine::IsInitialized();
        if (physInitHere) Kite::PhysicsEngine::Init();

        Kite::PhysicsSettings pSettings;
        pSettings.DeterministicSimulation = true;
        Kite::PhysicsScene physicsScene(pSettings);

        Kite::Scene islandScene;
        Kite::SceneSerializer islandSerializer(&islandScene, nullptr);
        const bool loadedIsland = islandSerializer.Deserialize(islandScenePath);
        ok &= Check(loadedIsland, "Deserialize Samples/Sandbox/Content/scenes/Island_Map.kitescene");
        const size_t islandEntities = islandScene.GetRegistry().view<Kite::IDComponent>().size();
        ok &= Check(islandEntities > 0u, "Island_Map.kitescene contains authored scene entities");

        // Run live runtime M55 humanoid combat/locomotion showcase on clean physics scene
        // (Island_Map plugin extensions like kite.foliage live in separate runtime plugin DLLs).
        Kite::Scene scene;
        auto floorEnt = scene.CreateEntity("M55_ShowcaseFloor");
        floorEnt.AddComponent<Kite::TransformComponent>(glm::vec3(0.0f, -0.5f, 0.0f));
        floorEnt.AddComponent<Kite::RigidBody3D>().MotionType = Kite::BodyMotionType::Static;
        auto& floorCol = floorEnt.AddComponent<Kite::CollisionShape3D>();
        floorCol.ShapeType = Kite::CollisionShapeType::Box;
        floorCol.HalfExtent = glm::vec3(50.0f, 0.5f, 50.0f);

        const auto rigDef = MakeHumanoidRigDef("IslandShowcaseRig");
        const auto rig = Kite::BuildAnimationSkeleton(rigDef);
        const auto walkA = BuildRuntimeClip(MakeHumanoidClipDef("WalkA", rigDef, glm::vec3(0, 0, 1.5f), 1.0f, true), *rig);
        const auto walkB = BuildRuntimeClip(MakeHumanoidClipDef("WalkB", rigDef, glm::vec3(0, 0, 3.0f), 1.0f, true), *rig);
        const auto swordLayerClip = BuildRuntimeClip(MakeHumanoidClipDef("SwordGuard", rigDef, glm::vec3(0.0f), 1.0f, false), *rig);
        const auto strikeClip = BuildRuntimeClip(MakeHumanoidClipDef("ComboStrike", rigDef, glm::vec3(0, 0, 2.5f), 0.8f, false, true), *rig);

        Kite::RigGraphDefinition rgDef;
        rgDef.Id = "rg_showcase";
        rgDef.Name = "ShowcasePostRig";
        rgDef.CompatibilitySignature = rigDef.CompatibilitySignature;
        {
            Kite::RigGraphNodeDefinition tw;
            tw.Id = "tw_arm";
            tw.OpCode = Kite::RigGraphOpCode::TwistDistribute;
            tw.PrimaryBone = "TwistR";
            tw.SecondaryBone = "HandR";
            tw.VecB = glm::vec3(1.0f, 0.0f, 0.0f);
            tw.ScalarB = 0.5f;
            rgDef.Nodes.push_back(tw);

            Kite::RigGraphNodeDefinition drv;
            drv.Id = "drv_hand";
            drv.OpCode = Kite::RigGraphOpCode::CorrectivePoseDriver;
            drv.PrimaryBone = "HandR";
            drv.TargetName = "ShowcaseStrikePose";
            drv.QuatA = glm::angleAxis(0.6f, glm::vec3(1.0f, 0.0f, 0.0f));
            drv.ConeAngleDegrees = 45.0f;
            rgDef.Nodes.push_back(drv);
        }
        std::shared_ptr<Kite::RigGraphProgram> rgProg;
        ok &= Check(Kite::RigGraphProgram::Compile(rgDef, *rig, rgProg) && rgProg != nullptr, "Compile Island Showcase RigGraph");

        Kite::AnimatorControllerDefinition linkDef;
        linkDef.Id = "ctrl_island_sword";
        linkDef.Name = "IslandSwordLayer";
        linkDef.ImplementsInterfaceName = "CombatIface";
        linkDef.CompatibilitySignature = rigDef.CompatibilitySignature;
        linkDef.Parameters.push_back({ "p_spd", "Speed", Kite::AnimatorParameterType::Float, 2.25f });
        linkDef.States.push_back({ "st_guard", "Guard", Kite::AnimationNodeType::Clip, "guard" });
        linkDef.EntryStateId = "st_guard";
        std::unordered_map<std::string, std::shared_ptr<const Kite::AnimationClip>> linkClips{ { "guard", swordLayerClip } };
        auto swordLayerProg = Kite::CompiledControllerProgram::Compile(linkDef, rig, linkClips);
        ok &= Check(swordLayerProg != nullptr, "Compile Island Showcase Sword LinkedLayer");

        Kite::AnimatorControllerDefinition ctrlDef;
        ctrlDef.Id = "ctrl_island_hero";
        ctrlDef.Name = "IslandHeroCtrl";
        ctrlDef.CompatibilitySignature = rigDef.CompatibilitySignature;
        ctrlDef.Parameters.push_back({ "p_spd", "Speed", Kite::AnimatorParameterType::Float, 2.25f });
        Kite::StateDefinition loco;
        loco.Id = "st_loco";
        loco.Name = "Locomotion";
        loco.NodeType = Kite::AnimationNodeType::BlendSpace1D;
        loco.BlendParameterX = "p_spd";
        loco.SyncGroupName = "HeroLocoSync";
        loco.BlendPoints = {
            { 1.5f, "walkA", "bp0" },
            { 3.0f, "walkB", "bp1" }
        };
        ctrlDef.States.push_back(loco);
        ctrlDef.EntryStateId = loco.Id;
        Kite::AnimLayerInterfaceDefinition iface;
        iface.Id = "iface_wpn";
        iface.InterfaceName = "CombatIface";
        iface.Slots.push_back({ "slot_wpn", "WeaponSlot", "CombatIface", { "Speed" }, 255 });
        ctrlDef.LayerInterfaces.push_back(iface);
        ctrlDef.PoseGraphNodes.push_back({ "pg_slot", "CombatSlot", "EvaluateSlot", "UpperBody", glm::vec2(0.0f), 255, "", "UpperBody" });
        ctrlDef.PoseGraphNodes.push_back({ "pg_link", "CombatLink", "InvokeLinkedLayer", "WeaponSlot", glm::vec2(0.0f), 255, "", "CombatIface" });
        ctrlDef.PoseGraphNodes.push_back({ "pg_rg", "PostRig", "ExecuteRigGraph", "rg_showcase", glm::vec2(0.0f), 255, "", "" });

        Kite::ControllerCompileExtras extras;
        extras.RigGraphs["rg_showcase"] = rgProg;
        std::unordered_map<std::string, std::shared_ptr<const Kite::AnimationClip>> heroClips{
            { "walkA", walkA },
            { "walkB", walkB }
        };
        auto heroProg = Kite::CompiledControllerProgram::Compile(ctrlDef, rig, heroClips, nullptr, &extras);
        ok &= Check(heroProg != nullptr, "Compile Island Showcase Hero Controller");

        Kite::AnimationMontageDefinition mntDef;
        mntDef.Id = "mnt_island_combo";
        mntDef.Name = "IslandComboMontage";
        mntDef.ClipRef = "strike";
        mntDef.SlotName = "UpperBody";
        mntDef.BlendInSeconds = 0.0f;
        mntDef.BlendOutSeconds = 0.05f;
        mntDef.RootMotionDominance = true;
        mntDef.Sections = {
            { "s0", "Slash1", 0.0f, 0.45f, "Followup", false, Kite::TransitionBlendMode::Inertialize, 0.04f },
            { "s1", "Followup", 0.45f, 0.80f, "", false, Kite::TransitionBlendMode::Inertialize, 0.04f }
        };
        mntDef.NotifyStates = {
            { "ns_hit", "HitboxActive", 0.10f, 0.40f, "Blade", 1.0f, 1, true }
        };
        mntDef.MotionWarpWindows = {
            { "mw_strike", "StrikeWarp", "StrikePoint", 0.0f, 0.78f, true, true, false, 0.0f, 0.0f, 1.0f }
        };
        std::shared_ptr<Kite::CompiledMontage> montage;
        ok &= Check(Kite::CompiledMontage::BuildFromDefinition(mntDef, *rig, strikeClip, montage) && montage != nullptr,
                    "Build Island Showcase Combo Montage");

        auto hero = scene.CreateEntity("M55_IslandHumanoidHero");
        hero.GetComponent<Kite::TransformComponent>().SetTranslationD(glm::dvec3(0.0, 0.0, 0.0));
        auto sm = std::make_shared<Kite::AnimationStateMachine>("IslandHeroSM");
        sm->SetResourceRig(rig);
        sm->BindCompiledProgram(heroProg);
        auto& ac = hero.AddComponent<Kite::AnimatorComponent>();
        ac.AnimatorInstance = std::make_shared<Kite::Animator>(rig);
        ac.AnimatorInstance->SetStateMachine(std::move(sm));
        ac.Playing = true;
        ac.ApplyRootMotion = true;
        auto& cc = hero.AddComponent<Kite::CharacterControllerComponent>();
        cc.ConsumeRootMotion = true;
        auto& skm = hero.AddComponent<Kite::SkeletalMeshComponent>();
        skm.Skinning = Kite::SkinningMode::LBS;
        auto& mw = hero.AddComponent<Kite::MotionWarpTargetComponent>();
        mw.SetTarget("StrikePoint", glm::dvec3(0.0, 0.0, 2.5));

        int beginCount = 0;
        int tickCount = 0;
        int endCount = 0;
        auto& evtBuf = hero.AddComponent<Kite::AnimationEventBufferComponent>();
        evtBuf.NotifyStateListeners.push_back({
            Kite::UUID(5502u),
            [&](const Kite::AnimationNotifyStateEvent& ev) {
                if (ev.NotifyName != "HitboxActive") return;
                if (ev.Phase == Kite::AnimationNotifyStatePhase::Begin) ++beginCount;
                else if (ev.Phase == Kite::AnimationNotifyStatePhase::Tick) ++tickCount;
                else if (ev.Phase == Kite::AnimationNotifyStatePhase::End) ++endCount;
            }
        });

        scene.OnRuntimeStart(&physicsScene);

        auto* smPtr = ac.AnimatorInstance->GetStateMachine().get();
        ok &= Check(smPtr != nullptr && smPtr->HasCompiledProgram(), "Showcase actor state machine active");
        if (!smPtr) {
            scene.OnRuntimeStop(&physicsScene);
            if (physInitHere && Kite::PhysicsEngine::IsInitialized()) Kite::PhysicsEngine::Shutdown();
            return false;
        }

        ok &= Check(smPtr->LinkLayerProgram("WeaponSlot", swordLayerProg), "Showcase LinkLayerProgram WeaponSlot succeeds");
        ok &= Check(smPtr->IsLayerLinked("WeaponSlot"), "Showcase WeaponSlot reports linked");
        const auto playRes = smPtr->MontagePlay(montage, "Slash1", 1.0f, 0.0f);
        ok &= Check(playRes.Status == Kite::ActionCommandStatus::Accepted, "Showcase MontagePlay Slash1 accepted");

        glm::dvec3 posAtWarpEnd{ 0.0 };
        for (int f = 0; f < 60; ++f) {
            scene.ExecuteFixedTick(Kite::Timestep(1.0f / 60.0f), &physicsScene);
            if (f == 28) {
                posAtWarpEnd = hero.GetComponent<Kite::TransformComponent>().GetLocalTranslationD();
            }
        }

        const auto finalPos = hero.GetComponent<Kite::TransformComponent>().GetLocalTranslationD();
        std::cout << "  [Island Showcase] NotifyState HitboxActive: Begin=" << beginCount
                  << " Tick=" << tickCount << " End=" << endCount
                  << ", MotionWarp atWarpEndZ=" << posAtWarpEnd.z << "m (target 2.5m), finalZ=" << finalPos.z << "m\n";

        ok &= Check(beginCount == 1 && tickCount > 0 && endCount == 1,
                    "Island Showcase NotifyState HitboxActive guarantees exact 1 Begin : N Tick : 1 End");
        ok &= Check(std::abs(posAtWarpEnd.z - 2.5) < 0.25, "Island Showcase MotionWarpTarget converges near z=2.5 at warp end (t=0.483s)");
        ok &= Check(smPtr->UnlinkLayerProgram("WeaponSlot") && !smPtr->IsLayerLinked("WeaponSlot"),
                    "Island Showcase UnlinkLayerProgram restores empty WeaponSlot cleanly");

        const auto& mats = ac.AnimatorInstance->GetSkinningMatrices();
        bool finiteMats = (mats.size() == rig->GetBoneCount());
        for (const auto& m : mats) {
            if (!std::isfinite(m[3].x) || !std::isfinite(m[3].y) || !std::isfinite(m[3].z)) {
                finiteMats = false;
                break;
            }
        }
        ok &= Check(finiteMats, "Island Showcase hero produces finite skinning matrices across 60 ticks");
        scene.OnRuntimeStop(&physicsScene);
        if (physInitHere && Kite::PhysicsEngine::IsInitialized()) Kite::PhysicsEngine::Shutdown();
        return ok;
    }

} // namespace

int main(int argc, char** argv) {
    int actors = 60;
    int frames = 10;
    for (int i = 1; i + 1 < argc; ++i) {
        if (std::strcmp(argv[i], "--actors") == 0) {
            actors = std::max(1, std::atoi(argv[i + 1]));
        } else if (std::strcmp(argv[i], "--frames") == 0) {
            frames = std::max(1, std::atoi(argv[i + 1]));
        }
    }

    const bool jobInitHere = !Kite::JobSystem::IsInitialized();
    if (jobInitHere) Kite::JobSystem::Init();

    bool ok = true;
    ok &= TestAssetLinterA005ToA008();
    ok &= TestProjectCookerMntgAndRiggStrictVFS();
    ok &= TestAnimationStudioM55Tools();
    ok &= TestM55CrowdBenchmark(actors, frames);
    ok &= TestIslandMapHumanoidShowcase();

    if (jobInitHere && Kite::JobSystem::IsInitialized()) Kite::JobSystem::Shutdown();

    if (!ok) {
        std::cerr << "KiteM55ClosureAndShowcaseTests: FAILED\n";
        return 1;
    }
    std::cout << "KiteM55ClosureAndShowcaseTests: ALL PASSED\n";
    return 0;
}
