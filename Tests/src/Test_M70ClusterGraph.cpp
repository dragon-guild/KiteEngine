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
#include <Kite/DestructibleComponent.hpp>
#include <Kite/DestructibleMeshAsset.hpp>
#include <Kite/FractureGenerator.hpp>
#include <Kite/JobSystem.hpp>
#include <Kite/PhysicsComponents.hpp>
#include <Kite/PhysicsEngine.hpp>
#include <Kite/PhysicsScene.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneDestructionSystem.hpp>
#include <Kite/SceneVFXSystem.hpp>
#include <Kite/ScenePhysicsBridge.hpp>

#include <chrono>
#include <cmath>
#include <cstring>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

using namespace Kite;

namespace {

    bool Assert(bool cond, const std::string& msg) {
        if (!cond) {
            std::cerr << "[FAIL] " << msg << "\n" << std::flush;
            return false;
        }
        return true;
    }

    std::shared_ptr<DestructibleMeshData> MakeTestWall(FractureMode mode, const std::string& name) {
        FractureRequest req;
        req.Name = name;
        req.Mode = mode;
        req.Seed = 2026u;
        req.BoundsMin = {-2.0f, 0.0f, -0.25f};
        req.BoundsMax = { 2.0f, 3.0f,  0.25f};
        req.BrickGrid = {5, 5, 1};
        req.SliceCount = 6u;
        req.AnchorHeightThreshold = 0.4f;
        req.EdgeStrengthPerArea = 60.0f;
        req.CookPhysicsHulls = true;
        auto data = std::make_shared<DestructibleMeshData>();
        if (!FractureGenerator::Generate(req, *data)) return nullptr;
        return data;
    }

} // namespace

int main(int argc, char** argv) {
    int soakShots = 0;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--soak-shots") == 0 && i + 1 < argc) {
            soakShots = std::atoi(argv[++i]);
        }
    }

    std::cout << "[Suite] Running M70 Wave 2 Tests (Lazy Swap, Anchor BFS, Real Through-Hole, Clusters, Sub-Fracture)...\n";
    bool ok = true;

    const bool ownsPhys = !PhysicsEngine::IsInitialized();
    const bool ownsJobs = !JobSystem::IsInitialized();
    if (ownsPhys) PhysicsEngine::Init();

    {
        PhysicsScene physScene;
        // Static floor to catch falling clusters/debris
        physScene.CreatePlane({0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, 50.0f);

        Scene scene;
        auto& dsys = scene.GetDestructionSystem();
        auto wallAsset = MakeTestWall(FractureMode::BrickMasonry, "TestWall");
        auto pillarAsset = MakeTestWall(FractureMode::PlanarSlice, "TestPillar");
        ok &= Assert(wallAsset != nullptr && pillarAsset != nullptr, "Failed to generate test assets");
        dsys.RegisterAsset("test://wall.kiteasset", wallAsset);
        dsys.RegisterAsset("test://pillar.kiteasset", pillarAsset);

        // 1. Spawn intact wall entity -> ZERO undamaged overhead
        auto& reg = scene.GetRegistry();
        const auto wallEnt = reg.create();
        auto& wtc = reg.emplace<TransformComponent>(wallEnt);
        wtc.Translation = {0.0f, 0.0f, 0.0f};
        wtc.WorldMatrix = glm::mat4(1.0f);
        auto& wrb = reg.emplace<RigidBody3D>(wallEnt);
        wrb.MotionType = BodyMotionType::Static;
        auto& wcol = reg.emplace<CollisionShape3D>(wallEnt);
        wcol.ShapeType = CollisionShapeType::Box;
        wcol.HalfExtent = {2.0f, 1.5f, 0.25f};
        wcol.Offset = {0.0f, 1.5f, 0.0f};
        auto& wdc = reg.emplace<DestructibleComponent>(wallEnt);
        wdc.DestructibleAssetPath = "test://wall.kiteasset";
        wdc.ThresholdL0 = 20.0f;
        wdc.ThresholdL1 = 20.0f;
        ScenePhysicsBridge::CreateBodyForEntity(scene, wallEnt, &physScene);

        ok &= Assert(dsys.GetActiveFracturedEntityCount() == 0u && dsys.GetActiveDebrisBodyCount() == 0u,
                     "Undamaged wall must have 0 active fractured state and 0 debris bodies");

        // Sub-threshold hit must NOT trigger lazy swap
        const uint32_t subHit = dsys.ApplyRadialDamage(scene, &physScene, {0.0f, 1.5f, 0.0f}, 0.8f, 5.0f, 1.0f);
        ok &= Assert(subHit == 0u && dsys.GetActiveFracturedEntityCount() == 0u && !wdc.IsFractured,
                     "Sub-threshold hit must preserve zero undamaged overhead");

        // 2. Center cannon hit punches real through-hole while anchored masonry stays Static
        const uint32_t detached = dsys.ApplyRadialDamage(scene, &physScene, {0.0f, 1.5f, 0.0f}, 0.95f, 120.0f, 18.0f);
        ok &= Assert(detached > 0u && dsys.GetActiveFracturedEntityCount() == 1u && wdc.IsFractured,
                     "Qualifying center hit must lazily fracture wall and mark fractured");
        ok &= Assert(wdc.IsFractured && wdc.RuntimeIntactRatio > 0.2f && wdc.RuntimeIntactRatio < 1.0f,
                     "Through-hole must keep anchored masonry Static (partial intact ratio)");
        ok &= Assert(dsys.GetActiveDebrisBodyCount() > 0u && dsys.GetActiveDebrisBodyCount() <= 128u,
                     "Detached chunks must spawn bounded DEBRIS bodies");

        // Step physics briefly so detached bricks clear the center opening, then raycast through the real hole
        for (int s = 0; s < 30; ++s) {
            physScene.Step(Timestep(1.0f / 60.0f));
            dsys.Step(scene, &physScene, 1.0f / 60.0f);
        }
        physScene.MarkBroadPhaseDirty();
        physScene.FlushBroadPhaseIfDirty();
        RayCastHit holeHit{};
        const bool rayHit = physScene.CastRay({0.0f, 1.5f, 2.0f}, {0.0f, 0.0f, -1.0f}, 4.0f, holeHit);
        const auto& stepTel = physScene.GetLastStepTelemetry();
        std::cout << "[Metric] Wall breach detached=" << detached
                  << " intactRatio=" << wdc.RuntimeIntactRatio
                  << " activeBodies=" << dsys.GetActiveDebrisBodyCount()
                  << " holeRayHit=" << (rayHit ? "YES" : "NO")
                  << " cookedRestores=" << stepTel.CookedShapeRestores << "\n";
        ok &= Assert(!rayHit, "Raycast straight through punched wall breach must NOT hit (real through-hole)");
        ok &= Assert(stepTel.CookedShapeRestores > 0u, "Destruction must restore pre-cooked KTDC PHYS ConvexHull shapes");

        // 3. Planar pillar cut detaches floating upper island as 1-3 dynamic compound clusters
        const auto pillarEnt = reg.create();
        auto& ptc = reg.emplace<TransformComponent>(pillarEnt);
        ptc.Translation = {6.0f, 0.0f, 0.0f};
        ptc.WorldMatrix = glm::translate(glm::mat4(1.0f), ptc.Translation);
        auto& pdc = reg.emplace<DestructibleComponent>(pillarEnt);
        pdc.DestructibleAssetPath = "test://pillar.kiteasset";
        pdc.ThresholdL0 = 15.0f;
        pdc.ThresholdL1 = 8.0f;
        const bool pilHit = dsys.ApplyPointDamage(scene, &physScene, pillarEnt,
                                                  {6.0f, 0.8f, 0.0f}, {0.0f, 0.0f, 1.0f}, 200.0f, 25.0f);
        const uint32_t pilDetached = dsys.GetLastImpactDetachedCount();
        ok &= Assert(pilHit && pilDetached >= 2u, "Cutting lower pillar slice must detach floating upper island");

        // Step physics so falling clusters hit floor and sub-fracture / sleep cleanly
        for (int s = 0; s < 120; ++s) {
            physScene.Step(Timestep(1.0f / 60.0f));
            dsys.Step(scene, &physScene, 1.0f / 60.0f);
        }
        std::cout << "[Metric] Pillar detached=" << pilDetached
                  << " macroClusters=" << dsys.GetTotalMacroClustersSpawned()
                  << " subFractures=" << dsys.GetTotalSubFractures()
                  << " activeBodiesAfter2s=" << dsys.GetActiveDebrisBodyCount() << "\n";
        ok &= Assert(dsys.GetTotalMacroClustersSpawned() > 0u,
                     "Hierarchical L0->L1 detachment must spawn macro compound clusters");
        ok &= Assert(dsys.GetTotalSubFractures() > 0u,
                     "Falling or blasted L1 macro cluster must sub-fracture into L2 leaf chunks");

        // 4. ResetDestructible restores clean intact state
        ok &= Assert(dsys.ResetDestructible(scene, &physScene, wallEnt) &&
                     dsys.ResetDestructible(scene, &physScene, pillarEnt), "ResetDestructible failed");
        ok &= Assert(dsys.GetActiveFracturedEntityCount() == 0u &&
                     dsys.GetActiveDebrisBodyCount() == 0u &&
                     wdc.RuntimeIntactRatio == 1.0f && !wdc.IsFractured,
                     "ResetDestructible must restore intact state and 0 debris bodies");

        // 4b. Stage 2.3: Unified Field System tests (CuttingBeam, GravityVortex lift+throw, Radial VFX kick)
        {
            DestructionFieldDesc cut{};
            cut.Kind = DestructionFieldKind::CuttingBeam;
            cut.Origin = { -3.0f, 1.35f, 0.0f };
            cut.TargetOrDirection = { 3.0f, 1.35f, 0.0f };
            cut.Radius = 0.65f;
            cut.StrainMagnitude = 220.0f;
            cut.ForceMagnitude = 10.0f;
            const auto cutRes = dsys.ApplyField(scene, &physScene, cut);
            ok &= Assert(cutRes.DetachedChunks > 0u && dsys.GetActiveDebrisBodyCount() > 0u,
                         "CuttingBeam field must slice wall and detach upper chunks");

            // Measure active debris Y height, pull upward with GravityVortex, verify lift against gravity
            const glm::vec3 vortexOrigin{ 0.0f, 4.5f, 2.0f };
            DestructionFieldDesc pull{};
            pull.Kind = DestructionFieldKind::GravityVortex;
            pull.Origin = vortexOrigin;
            pull.Radius = 10.0f;
            pull.ForceMagnitude = 24.0f;
            pull.DeltaTime = 1.0f / 60.0f;
            float beforeSumY = 0.0f;
            std::vector<DestructibleChunkDrawInstance> d0, d1;
            dsys.CollectActiveChunkDraws(d0, &physScene);
            for (const auto& di : d0) beforeSumY += di.WorldTransform[3].y;

            uint32_t lifted = 0u;
            for (int s = 0; s < 25; ++s) {
                lifted = std::max(lifted, dsys.ApplyField(scene, &physScene, pull).AffectedDynamicBodies);
                physScene.Step(Timestep(1.0f / 60.0f));
                dsys.Step(scene, &physScene, 1.0f / 60.0f);
            }
            dsys.CollectActiveChunkDraws(d1, &physScene);
            float afterSumY = 0.0f;
            for (const auto& di : d1) afterSumY += di.WorldTransform[3].y;
            ok &= Assert(lifted > 0u && afterSumY > beforeSumY,
                         "GravityVortex must lift dynamic debris upward against gravity");

            // Throw pulse along +Z
            DestructionFieldDesc throwField{};
            throwField.Kind = DestructionFieldKind::GravityVortex;
            throwField.Origin = vortexOrigin;
            throwField.TargetOrDirection = { 0.0f, 0.0f, 1.0f };
            throwField.Radius = 12.0f;
            throwField.ForceMagnitude = -26.0f;
            const auto throwRes = dsys.ApplyField(scene, &physScene, throwField);
            ok &= Assert(throwRes.AffectedDynamicBodies > 0u, "GravityVortex throw pulse must affect debris bodies");

            // Radial VFX particle impulse check (ensure pooled debris emitter has active particles)
            scene.GetVFXSystem().TriggerDestructionDebrisBurst({0.0f, 1.5f, 0.0f}, {0.0f, 0.0f, 1.0f}, 12.0f, 24u, &physScene);
            DestructionFieldDesc rad{};
            rad.Kind = DestructionFieldKind::RadialImpulse;
            rad.Origin = { 0.0f, 1.5f, 0.0f };
            rad.Radius = 5.0f;
            rad.StrainMagnitude = 0.0f;
            rad.ForceMagnitude = 12.0f;
            rad.AffectDestructibles = false;
            const auto radRes = dsys.ApplyField(scene, &physScene, rad);
            std::cout << "[Metric] Fields: cutDetached=" << cutRes.DetachedChunks
                      << " vortexLifted=" << lifted
                      << " throwBodies=" << throwRes.AffectedDynamicBodies
                      << " vfxKicked=" << radRes.AffectedVFXParticles << "\n";
            ok &= Assert(radRes.AffectedVFXParticles > 0u, "RadialImpulse field must kick active VFX particles");
            dsys.ResetDestructible(scene, &physScene, wallEnt);
        }

        // 5. Optional 100-shot soak test (run with --soak-shots 100 in M70-E0/E1)
        const int numShots = (soakShots > 0) ? soakShots : 5;
        double maxImpactMs = 0.0;
        double maxPhysMs = 0.0;
        size_t maxBodies = 0u;
        for (int shot = 0; shot < numShots; ++shot) {
            if (shot % 10 == 0) {
                dsys.ResetDestructible(scene, &physScene, wallEnt);
            }
            const float ox = std::sin(static_cast<float>(shot) * 1.3f) * 1.4f;
            const float oy = 0.8f + std::fmod(static_cast<float>(shot) * 0.43f, 1.6f);
            const auto t0 = std::chrono::steady_clock::now();
            dsys.ApplyRadialDamage(scene, &physScene, {ox, oy, 0.0f}, 1.0f, 120.0f, 18.0f);
            const auto t1 = std::chrono::steady_clock::now();
            physScene.Step(Timestep(1.0f / 60.0f));
            dsys.Step(scene, &physScene, 1.0f / 60.0f);
            const auto t2 = std::chrono::steady_clock::now();

            maxImpactMs = std::max(maxImpactMs, std::chrono::duration<double, std::milli>(t1 - t0).count());
            maxPhysMs = std::max(maxPhysMs, std::chrono::duration<double, std::milli>(t2 - t1).count());
            maxBodies = std::max(maxBodies, dsys.GetActiveDebrisBodyCount());
        }
        dsys.Clear(&physScene);
        std::cout << "[Metric] Soak(" << numShots << " shots): maxImpactMs=" << maxImpactMs
                  << " maxPhysMs=" << maxPhysMs
                  << " maxDebrisBodies=" << maxBodies
                  << " recycled=" << dsys.GetTotalRecycledBodies()
                  << " endBodies=" << dsys.GetActiveDebrisBodyCount() << "\n";
        ok &= Assert(maxBodies <= 128u && dsys.GetActiveDebrisBodyCount() == 0u,
                     "Debris pool must stay bounded <= 128 and clear to 0");
    }

    if (ownsPhys) PhysicsEngine::Shutdown();
    if (ownsJobs && JobSystem::IsInitialized() && JobSystem::IsMainThread()) JobSystem::Shutdown();
    return ok ? 0 : 1;
}
