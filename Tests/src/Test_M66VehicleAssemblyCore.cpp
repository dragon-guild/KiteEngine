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

#include <Kite/Components.hpp>
#include <Kite/Entity.hpp>
#include <Kite/JobSystem.hpp>
#include <Kite/Log.hpp>
#include <Kite/PhysicsComponents.hpp>
#include <Kite/PhysicsScene.hpp>
#include <Kite/PluginRuntime.hpp>
#include <Kite/PluginSDK.hpp>
#include <Kite/PluginServices.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneSerializer.hpp>
#include <Kite/VehicleBlueprint.hpp>

#include "KiteVehicle/VehicleAssemblySolver.hpp"
#include "KiteVehicle/VehicleModularRuntime.hpp"
#include "KiteVehicle/VehicleModularTypes.hpp"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace {

using namespace Kite;
using namespace KiteVehicle;

struct TestFail {
    std::string Message;
};

void Require(bool cond, const char* msg) {
    if (!cond) {
        throw TestFail{ msg ? msg : "Assertion failed" };
    }
}

bool Near(float a, float b, float eps = 1e-3f) {
    return std::fabs(a - b) <= eps;
}

std::string HexDecode(std::string_view hex) {
    std::string out;
    out.reserve(hex.size() / 2u);
    auto nib = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    for (std::size_t i = 0u; i + 1u < hex.size(); i += 2u) {
        const int hi = nib(hex[i]), lo = nib(hex[i + 1u]);
        if (hi < 0 || lo < 0) break;
        out.push_back(static_cast<char>((hi << 4) | lo));
    }
    return out;
}

const SDK::RuntimeServices* g_Runtime = nullptr;
const SDK::PhysicsService* g_Physics = nullptr;
std::uint64_t g_Owner = 0u;

const PluginRuntime::PluginDescriptor* GetTestDesc() noexcept {
    static const PluginRuntime::PluginDescriptor d{
        sizeof(PluginRuntime::PluginDescriptor),
        PluginRuntime::kPluginAbiVersion,
        "kite.vehicle",
        "VehicleTestRuntime",
        KITE_PLUGIN_BUILD_CONFIGURATION,
        KITE_PLUGIN_SDK_FINGERPRINT,
        KITE_PLUGIN_TOOLCHAIN_FINGERPRINT
    };
    return &d;
}

bool StartTestPlugin(const PluginRuntime::PluginHostApi* host) noexcept {
    if (!host) return false;
    g_Owner = host->owner_id;
    g_Runtime = static_cast<const SDK::RuntimeServices*>(
        host->get_service(host->user_data, SDK::RuntimeService, sizeof(SDK::RuntimeServices)));
    g_Physics = static_cast<const SDK::PhysicsService*>(
        host->get_service(host->user_data, SDK::PhysicsServiceId, sizeof(SDK::PhysicsService)));
    if (!g_Runtime || !g_Physics || g_Physics->StructSize < sizeof(SDK::PhysicsService)) {
        return false;
    }
    return RegisterModularVehicleComponents(g_Runtime, g_Physics, g_Owner);
}

void StopTestPlugin() noexcept {
    UnregisterModularVehicleState();
    g_Physics = nullptr;
    g_Runtime = nullptr;
    g_Owner = 0u;
}

} // namespace

int main() {
    Log::Init();
    try {

    // 1. VehicleBlueprint BlockText & KTDC VBLP binary round-trip + validation rejects.
    {
        VehicleBlueprintData bp{};
        bp.Name = "Rig4x4";
        bp.SchemaVersion = 1u;
        bp.SoundCuePath = "Audio/Engine.kiteasset";
        bp.VfxPresetPath = "VFX/Exhaust.kiteasset";

        VehicleBlueprintPart chassis{};
        chassis.PartId = "chassis";
        chassis.PrefabPath = "Prefabs/Chassis.kiteasset";
        chassis.PartRole = "Chassis";
        chassis.MassKg = 1000.0f;
        chassis.HalfExtents = { 0.9f, 0.25f, 2.0f };
        chassis.Sockets.push_back({
            ComputeMountSocketId("engine_bay"), "engine_bay",
            MountSocketCategory::StructuralBolt, MountSocketGender::Female, MountSocketSizeTier::Standard,
            { 0.0f, 0.2f, 1.0f }, { 1.0f, 0.0f, 0.0f, 0.0f }, 20000.0f, 35.0f
        });
        bp.Parts.push_back(chassis);

        VehicleBlueprintPart engine{};
        engine.PartId = "engine_v8";
        engine.PartRole = "Engine";
        engine.LocalPosition = { 0.0f, 0.2f, 1.0f };
        engine.MassKg = 220.0f;
        engine.HalfExtents = { 0.4f, 0.35f, 0.45f };
        engine.Sockets.push_back({
            ComputeMountSocketId("mount_bot"), "mount_bot",
            MountSocketCategory::StructuralBolt, MountSocketGender::Male, MountSocketSizeTier::Standard,
            { 0.0f, -0.2f, 0.0f }, { 1.0f, 0.0f, 0.0f, 0.0f }, 20000.0f, 35.0f
        });
        bp.Parts.push_back(engine);

        bp.SocketLinks.push_back({ "chassis", "engine_bay", "engine_v8", "mount_bot", false, 0u });
        bp.ShaftLinks.push_back({ "engine_v8", "crank_out", "chassis", "input", 1800.0f, 30.0f, 0.3f });
        bp.WireLinks.push_back({ "chassis", "engine_v8", 0u, 1u });
        bp.PipeLinks.push_back({ "chassis", "engine_v8", 0u, 12.5f });

        std::string err;
        Require(VehicleBlueprintCodec::Validate(bp, &err), ("Blueprint validate failed: " + err).c_str());

        const std::string text = VehicleBlueprintCodec::SerializeText(bp);
        VehicleBlueprintData fromText{};
        Require(VehicleBlueprintCodec::ParseText(text, fromText, &err), ("ParseText failed: " + err).c_str());
        Require(fromText == bp, "VehicleBlueprint text round-trip mismatch");

        std::vector<u8> bin;
        Require(VehicleBlueprintCodec::EncodeBinary(bp, bin, &err), ("EncodeBinary failed: " + err).c_str());
        Require(bin.size() >= 12u && std::memcmp(bin.data(), "KTDC", 4) == 0 && std::memcmp(bin.data() + 8, "VBLP", 4) == 0,
                "Expected KTDC VBLP header");
        VehicleBlueprintData fromBin{};
        Require(VehicleBlueprintCodec::DecodeBinary(bin.data(), bin.size(), fromBin, &err), ("DecodeBinary failed: " + err).c_str());
        Require(fromBin == bp, "VehicleBlueprint KTDC VBLP binary round-trip mismatch");

        // Validation rejections.
        VehicleBlueprintData badMass = bp;
        badMass.Parts[0].MassKg = -5.0f;
        Require(!VehicleBlueprintCodec::Validate(badMass), "Negative mass must fail validation");
        VehicleBlueprintData badNan = bp;
        badNan.Parts[0].LocalPosition.x = std::numeric_limits<float>::quiet_NaN();
        Require(!VehicleBlueprintCodec::Validate(badNan), "NaN position must fail validation");
        VehicleBlueprintData dupId = bp;
        dupId.Parts[1].PartId = dupId.Parts[0].PartId;
        Require(!VehicleBlueprintCodec::Validate(dupId), "Duplicate PartId must fail validation");

        Require(AreMountSocketsCompatible(MountSocketCategory::ShaftPort, MountSocketGender::Male, MountSocketSizeTier::Standard,
                                          MountSocketCategory::ShaftPort, MountSocketGender::Female, MountSocketSizeTier::Standard),
                "Compatible ShaftPort sockets rejected");
        Require(!AreMountSocketsCompatible(MountSocketCategory::ShaftPort, MountSocketGender::Male, MountSocketSizeTier::Small,
                                           MountSocketCategory::ShaftPort, MountSocketGender::Female, MountSocketSizeTier::Heavy),
                "Mismatched SizeTier sockets should be rejected");
    }

    // 2. Unified modular SampleVehicle.kitescene check (VehicleAssembly + 5 ModularPart entities).
    {
        const std::filesystem::path samplePath =
            std::filesystem::path(KITE_SOURCE_DIR) / "Plugins/Vehicle/Content/Scenes/SampleVehicle.kitescene";
        std::ifstream in(samplePath);
        Require(in.good(), "SampleVehicle.kitescene missing");
        std::ostringstream ss;
        ss << in.rdbuf();
        const std::string sceneText = ss.str();
        Scene sampleScene;
        SceneSerializer ser(&sampleScene);
        Require(ser.DeserializeFromString(sceneText), "SampleVehicle.kitescene failed to deserialize");
        std::size_t assemblyCount = 0u;
        std::size_t partCount = 0u;
        std::size_t pos = 0u;
        while ((pos = sceneText.find("KitePlugin_", pos)) != std::string::npos) {
            const auto colon = sceneText.find(':', pos);
            if (colon != std::string::npos) {
                const std::string typeId = HexDecode(sceneText.substr(pos + 11u, colon - (pos + 11u)));
                if (typeId == kVehicleAssemblyTypeId) ++assemblyCount;
                else if (typeId == kModularPartTypeId) ++partCount;
            }
            pos += 11u;
        }
        Require(assemblyCount == 1u && partCount == 5u,
                "SampleVehicle.kitescene must contain 1 VehicleAssembly and 5 ModularPart components");
    }

    // 3. Exact parallel-axis mass / CoM / inertia tensor + connected-component breakoff + release velocity.
    {
        const MassPartInput parts[2] = {
            { 0u, 100.0f, { 1.0f, 1.0f, 1.0f }, { -1.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f, 0.0f } },
            { 0u, 300.0f, { 1.0f, 1.0f, 1.0f }, {  1.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f, 0.0f } },
        };
        const CompositeMassProperties mp = ComputeCompositeMassProperties(parts, 2u);
        Require(Near(mp.TotalMassKg, 400.0f), "Composite mass mismatch");
        Require(Near(mp.CenterOfMass[0], 0.5f) && Near(mp.CenterOfMass[1], 0.0f) && Near(mp.CenterOfMass[2], 0.0f),
                "Composite CoM mismatch");
        // Local box (2x2x2): I_local = m/12 * (4+4) = 2/3 * m.
        // d0 = -1.5, d1 = +0.5 => Iyy = 2/3*(100+300) + 100*2.25 + 300*0.25 = 266.6667 + 225 + 75 = 566.6667
        // Ixx = 2/3*400 = 266.6667 (offset along X adds 0 to Ixx).
        Require(Near(mp.PrincipalInertia[0], 266.6667f, 0.1f), "Ixx analytical mismatch");
        Require(Near(mp.PrincipalInertia[1], 566.6667f, 0.1f), "Iyy parallel-axis mismatch");
        Require(Near(mp.PrincipalInertia[2], 566.6667f, 0.1f), "Izz parallel-axis mismatch");

        // Connected-component split: 0(root) - 1(beam) - 2(wheel) - 3(bumper); remove 1 => {2,3} detached.
        const PartEdge edges[3] = { {0u, 1u}, {1u, 2u}, {2u, 3u} };
        const std::uint8_t removed[4] = { 0u, 1u, 0u, 0u };
        const DetachSplitResult split = ComputeConnectedComponentsAfterDetach(4u, 0u, edges, 3u, removed);
        Require(split.SurvivingMask[0] == 1u && split.SurvivingMask[1] == 0u &&
                split.SurvivingMask[2] == 0u && split.SurvivingMask[3] == 0u,
                "Surviving root mask mismatch");
        Require(split.DetachedIslands.size() == 1u && split.DetachedIslands[0].size() == 2u &&
                split.DetachedIslands[0][0] == 2u && split.DetachedIslands[0][1] == 3u,
                "Detached island mismatch");

        const float vRoot[3] = { 10.0f, 0.0f, 0.0f };
        const float omega[3] = { 0.0f, 2.0f, 0.0f };
        const float pPart[3] = { 0.0f, 0.0f, 3.0f };
        const float pCom[3]  = { 0.0f, 0.0f, 0.0f };
        float vOut[3]{};
        ComputeReleaseVelocity(vRoot, omega, pPart, pCom, vOut);
        // (0,2,0) x (0,0,3) = (6,0,0) => vOut = (16, 0, 0)
        Require(Near(vOut[0], 16.0f) && Near(vOut[1], 0.0f) && Near(vOut[2], 0.0f),
                "Release velocity cross-product mismatch");
    }

    // 4. Live SDK::PhysicsService v2 + M65 POD reflection / EntityUUID remap + StopOwner joint cleanup.
    {
        PluginRuntime::RegistrationRegistry reg;
        PluginServiceSession services(reg);
        std::string err;
        Require(services.Bind(err), ("PluginServiceSession Bind failed: " + err).c_str());

        PluginRuntime::LoadRequest req{};
        req.Expected.PluginId = "kite.vehicle";
        req.Expected.ModuleName = "VehicleTestRuntime";
        req.Expected.Product = Plugin::ProductKind::Runtime;
        req.Expected.Configuration = KITE_PLUGIN_BUILD_CONFIGURATION;
        req.Expected.SdkFingerprint = KITE_PLUGIN_SDK_FINGERPRINT;
        req.Expected.ToolchainFingerprint = KITE_PLUGIN_TOOLCHAIN_FINGERPRINT;
        services.Attach(req);

        PluginRuntime::NativePlugin plugin;
        Require(plugin.LoadStatic(req, { &GetTestDesc, &StartTestPlugin, &StopTestPlugin }, reg, err),
                ("LoadStatic failed: " + err).c_str());

        PhysicsScene physics;
        Scene scene;
        const std::uint64_t sceneId = scene.GetInstanceId();

        // Static floor.
        Entity floorEnt = scene.CreateEntity("Floor");
        auto& floorRb = floorEnt.AddComponent<RigidBody3D>();
        floorRb.MotionType = BodyMotionType::Static;
        floorRb.RuntimeBodyID = PhysicsBodyHandle{ physics.CreateBox({ 0.0f, -0.5f, 0.0f }, { 50.0f, 0.5f, 50.0f }, false).GetIndexAndSequenceNumber() };

        // Two dynamic entities sharing same assembly collision group.
        Entity rootEnt = scene.CreateEntity("AssemblyRoot");
        auto& rootRb = rootEnt.AddComponent<RigidBody3D>();
        rootRb.MotionType = BodyMotionType::Dynamic;
        rootRb.RuntimeBodyID = PhysicsBodyHandle{
            physics.CreateBox({ 0.0f, 2.0f, 0.0f }, { 0.9f, 0.25f, 2.0f }, true, 0.5f, 0.0f, 100.0f).GetIndexAndSequenceNumber()
        };
        BodyDesc auxDesc{};
        auxDesc.Position = { 0.0f, 2.0f, 0.0f };
        auxDesc.IsDynamic = true;
        auxDesc.Mass = 50.0f;
        auxDesc.UserData = static_cast<std::uint64_t>(rootEnt.GetUUID());
        physics.SetBodyPositionAndRotation(rootRb.RuntimeBodyID, { 0.0f, 2.0f, 0.0f }, { 1.0f, 0.0f, 0.0f, 0.0f });

        Entity partEnt = scene.CreateEntity("PartB");
        auto& partRb = partEnt.AddComponent<RigidBody3D>();
        partRb.MotionType = BodyMotionType::Dynamic;
        partRb.RuntimeBodyID = PhysicsBodyHandle{
            physics.CreateBox({ 0.0f, 2.0f, 0.0f }, { 0.5f, 0.5f, 0.5f }, true, 0.5f, 0.0f, 50.0f).GetIndexAndSequenceNumber()
        };

        scene.OnRuntimeStart(&physics);

        const SDK::EntityRef rootRef{ sceneId, static_cast<std::uint64_t>(rootEnt.GetUUID()) };
        const SDK::EntityRef partRef{ sceneId, static_cast<std::uint64_t>(partEnt.GetUUID()) };

        // Attach M65 schema-reflected VehicleAssembly + ModularPart and verify auto Clone EntityUUID remap.
        Require(g_Runtime->SetComponent(g_Runtime->User, g_Owner, rootRef, kVehicleAssemblyTypeId, "", 0u),
                "SetComponent VehicleAssembly failed");
        Require(g_Runtime->SetComponent(g_Runtime->User, g_Owner, partRef, kModularPartTypeId, "", 0u),
                "SetComponent ModularPart failed");
        auto* asmComp = static_cast<VehicleAssemblyComponent*>(
            g_Runtime->GetComponentByHandle(g_Runtime->User, g_Owner, rootRef, GetVehicleAssemblyHandle()));
        auto* partComp = static_cast<ModularPartComponent*>(
            g_Runtime->GetComponentByHandle(g_Runtime->User, g_Owner, partRef, GetModularPartHandle()));
        Require(asmComp && partComp, "Handle lookup failed for modular components");
        asmComp->RootPartEntity = rootRef.Entity;
        asmComp->AssemblyGroupId = 7u;
        partComp->AssemblyRootEntity = rootRef.Entity;
        partComp->IsBolted = 1u;
        partComp->MassKg = 200.0f;
        partComp->LocalOffset[1] = 0.5f;

        // Verify M65 auto-Clone EntityUUID remap with zero custom Clone hook.
        Entity dupRoot = scene.DuplicateEntity(rootEnt, &physics);
        Require(dupRoot, "DuplicateEntity failed");
        const SDK::EntityRef dupRef{ sceneId, static_cast<std::uint64_t>(dupRoot.GetUUID()) };
        auto* dupAsm = static_cast<VehicleAssemblyComponent*>(
            g_Runtime->GetComponentByHandle(g_Runtime->User, g_Owner, dupRef, GetVehicleAssemblyHandle()));
        Require(dupAsm && dupAsm->RootPartEntity == dupRef.Entity && dupAsm->AssemblyGroupId == 7u,
                "M65 auto-Clone did not remap VehicleAssembly::RootPartEntity");
        scene.DestroyEntity(dupRoot, &physics);

        // Rebuild dynamic compound body.
        ModularPartComponent* partPtrs[1] = { partComp };
        SDK::EntityRef partRefs[1] = { partRef };
        Require(RebuildAssemblyCompound(g_Physics, g_Owner, rootRef, *asmComp, partPtrs, partRefs, 1u),
                "RebuildAssemblyCompound failed");
        Require(Near(asmComp->TotalMassKg, 200.0f) && physics.GetCompoundSubShapeCount(rootRb.RuntimeBodyID) == 1u,
                "Compound mass or sub-shape count mismatch");

        // Self-collision isolation via assembly group ID.
        Require(g_Physics->SetBodyAssemblyCollisionGroup(g_Physics->User, g_Owner, rootRef, 7u, 0u) == SDK::PhysicsStatus::Ok &&
                g_Physics->SetBodyAssemblyCollisionGroup(g_Physics->User, g_Owner, partRef, 7u, 1u) == SDK::PhysicsStatus::Ok,
                "SetBodyAssemblyCollisionGroup failed");

        // Dynamic joint creation + owner teardown safety.
        SDK::DynamicJointDescPOD jDesc{};
        jDesc.StructSize = sizeof(jDesc);
        jDesc.Version = SDK::Version;
        jDesc.Kind = SDK::DynamicJointKind::Hinge;
        jDesc.EntityA = rootRef;
        jDesc.EntityB = partRef;
        jDesc.AxisA[1] = 1.0f; jDesc.NormalA[0] = 1.0f;
        jDesc.AxisB[1] = 1.0f; jDesc.NormalB[0] = 1.0f;
        std::uint64_t jointId = 0u;
        Require(g_Physics->CreateDynamicJoint(g_Physics->User, g_Owner, sceneId, &jDesc, &jointId) == SDK::PhysicsStatus::Ok && jointId != 0u,
                "CreateDynamicJoint failed");

        // BatchWheelCast against floor.
        SDK::WheelCastRequestPOD wReq{};
        wReq.StructSize = sizeof(wReq);
        wReq.Version = SDK::Version;
        wReq.Origin[0] = 0.0f; wReq.Origin[1] = 1.5f; wReq.Origin[2] = 0.0f;
        wReq.Direction[0] = 0.0f; wReq.Direction[1] = -1.0f; wReq.Direction[2] = 0.0f;
        wReq.MaxDistance = 5.0f;
        wReq.Radius = 0.35f;
        wReq.UseSphereCast = 1u;
        wReq.IgnoreTriggers = 1u;
        wReq.LayerMask = 0xFFFFFFFFu;
        wReq.IgnoreEntity = rootRef;
        SDK::WheelCastResultPOD wRes{};
        Require(g_Physics->BatchWheelCast(g_Physics->User, g_Owner, sceneId, &wReq, &wRes, 1u) == SDK::PhysicsStatus::Ok && wRes.HasHit != 0u,
                "BatchWheelCast failed to hit floor");

        // Drop a heavy body from y=5 to verify DrainAssemblyImpactEvents captures non-zero impulse.
        physics.SetBodyPositionAndRotation(rootRb.RuntimeBodyID, { 0.0f, 3.0f, 0.0f }, { 1.0f, 0.0f, 0.0f, 0.0f });
        physics.SetLinearVelocity(rootRb.RuntimeBodyID, { 0.0f, -20.0f, 0.0f });
        for (int s = 0; s < 30; ++s) physics.Step(Timestep(1.0f / 60.0f));
        SDK::AssemblyImpactEventPOD impacts[32]{};
        std::uint32_t impactCount = 0u;
        Require(g_Physics->DrainAssemblyImpactEvents(g_Physics->User, g_Owner, sceneId, impacts, 32u, &impactCount) == SDK::PhysicsStatus::Ok &&
                impactCount > 0u,
                "Expected DrainAssemblyImpactEvents to record floor impact");

        // Destroy plugin => teardown hook must safely destroy joint without crashing.
        Require(g_Physics->DestroyDynamicJoint(g_Physics->User, g_Owner, sceneId, jointId) == SDK::PhysicsStatus::Ok,
                "DestroyDynamicJoint failed");
        Require(g_Physics->CreateDynamicJoint(g_Physics->User, g_Owner, sceneId, &jDesc, &jointId) == SDK::PhysicsStatus::Ok,
                "Re-create joint before StopOwner failed");

        scene.OnRuntimeStop(&physics);
        plugin.Stop();
        services.Stop();
    }

    std::cout << "[PASS] KiteM66VehicleAssemblyCoreTests\n" << std::flush;
    if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) JobSystem::Shutdown();
    return 0;
    } catch (const TestFail& ex) {
        std::cerr << "[FAIL] " << ex.Message << "\n" << std::flush;
        if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) JobSystem::Shutdown();
        return 1;
    } catch (const std::exception& ex) {
        std::cerr << "[FAIL] Unexpected exception: " << ex.what() << "\n" << std::flush;
        if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) JobSystem::Shutdown();
        return 1;
    }
}
