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

#include <Kite/CharacterController.hpp>
#include <Kite/JobSystem.hpp>
#include <Kite/Log.hpp>
#include <Kite/MemoryTelemetry.hpp>
#include <Kite/PhysicsEngine.hpp>
#include <Kite/PhysicsScene.hpp>

#include <glm/glm.hpp>

#include <cmath>
#include <iostream>

namespace {

    bool Check(bool cond, const char* msg) {
        if (!cond) {
            std::cerr << "[FAIL] " << msg << "\n";
        }
        return cond;
    }

    bool TestDoubleOverloadsNearOrigin() {
        std::cout << "[Test] DoubleOverloadsNearOrigin (JPH_DOUBLE_PRECISION="
                  << (Kite::PhysicsScene::IsDoublePrecisionEnabled() ? "ON" : "OFF") << ")...\n";
        bool ok = true;

        Kite::PhysicsScene physicsScene;
        Kite::BodyDesc desc;
        desc.Shape.Kind = Kite::PhysicsShapeKind::Box;
        desc.Shape.HalfExtent = glm::vec3(1.0f);
        desc.IsDynamic = false;
        desc.PositionD = glm::dvec3(12.25, -4.5, 8.75);
        desc.UseDoublePosition = true;
        const Kite::PhysicsBodyHandle body = physicsScene.CreateBody(desc);
        ok &= Check(!body.IsInvalid(), "BodyDesc::UseDoublePosition creates body");

        const glm::dvec3 posRead = physicsScene.GetBodyPositionD(body);
        ok &= Check(glm::length(posRead - desc.PositionD) < 1e-4, "GetBodyPositionD matches initial PositionD");

        const glm::dvec3 movedPos(30.125, 2.5, -18.375);
        physicsScene.SetBodyPositionAndRotationD(body, movedPos);
        physicsScene.OptimizeBroadPhase();
        ok &= Check(glm::length(physicsScene.GetBodyPositionD(body) - movedPos) < 1e-4,
                    "SetBodyPositionAndRotationD updates position");

        Kite::RayCastHitD hitD;
        const bool hitOk = physicsScene.CastRayD(movedPos + glm::dvec3(0.0, 5.0, 0.0), glm::vec3(0.0f, -1.0f, 0.0f), 10.0, hitD);
        ok &= Check(hitOk && glm::length(hitD.Position - (movedPos + glm::dvec3(0.0, 1.0, 0.0))) < 1e-3,
                    "CastRayD hits top face accurately");

        Kite::CharacterControllerSettings ccSettings;
        ccSettings.EnableInnerBody = false;
        const glm::dvec3 ccInit(movedPos.x, movedPos.y + 1.1, movedPos.z);
        Kite::CharacterController cc(physicsScene, ccInit, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), ccSettings);
        ok &= Check(glm::length(cc.GetPositionD() - ccInit) < 1e-4, "CharacterController::GetPositionD matches dvec3 init");
        const glm::dvec3 ccMoved(movedPos.x + 0.25, movedPos.y + 1.1, movedPos.z - 0.25);
        cc.SetPositionD(ccMoved);
        ok &= Check(glm::length(cc.GetPositionD() - ccMoved) < 1e-4, "CharacterController::SetPositionD updates dvec3 position");

        return ok;
    }

    bool TestFarOriginDoublePrecisionQualification() {
        if (!Kite::PhysicsScene::IsDoublePrecisionEnabled()) {
            std::cout << "[Skip] FarOriginDoublePrecisionQualification: compiled in single-precision mode (tested in build-dp)\n";
            return true;
        }
        std::cout << "[Test] FarOriginDoublePrecisionQualification at +/-12,000 m...\n";
        bool ok = true;

        Kite::PhysicsSettings settings;
        settings.Gravity = glm::vec3(0.0f, -9.81f, 0.0f);
        Kite::PhysicsScene physicsScene(settings);

        const glm::dvec3 floorPos(12000.00025, 500.0, -12000.00075);
        Kite::BodyDesc floorDesc;
        floorDesc.Shape.Kind = Kite::PhysicsShapeKind::Box;
        floorDesc.Shape.HalfExtent = glm::vec3(20.0f, 1.0f, 20.0f);
        floorDesc.IsDynamic = false;
        floorDesc.PositionD = floorPos;
        floorDesc.UseDoublePosition = true;
        const Kite::PhysicsBodyHandle floorHandle = physicsScene.CreateBody(floorDesc);
        ok &= Check(!floorHandle.IsInvalid(), "Created floor at +/-12,000 m");

        // Box placed cleanly at rest slightly above floor top (y = 501.0 + 0.5 = 501.5)
        const glm::dvec3 boxInitPos(12000.00025, 501.52, -12000.00075);
        Kite::BodyDesc boxDesc;
        boxDesc.Shape.Kind = Kite::PhysicsShapeKind::Box;
        boxDesc.Shape.HalfExtent = glm::vec3(0.5f);
        boxDesc.IsDynamic = true;
        boxDesc.Mass = 10.0f;
        boxDesc.Friction = 0.8f;
        boxDesc.PositionD = boxInitPos;
        boxDesc.UseDoublePosition = true;
        const Kite::PhysicsBodyHandle boxHandle = physicsScene.CreateBody(boxDesc);
        ok &= Check(!boxHandle.IsInvalid(), "Created dynamic box at +/-12,000 m");

        physicsScene.OptimizeBroadPhase();

        glm::dvec3 step59Pos(0.0);
        for (int i = 0; i < 60; ++i) {
            physicsScene.Step(Kite::Timestep(1.0f / 60.0f));
            if (i == 58) {
                step59Pos = physicsScene.GetBodyPositionD(boxHandle);
            }
        }
        const glm::dvec3 step60Pos = physicsScene.GetBodyPositionD(boxHandle);
        const double lateralDrift = glm::length(glm::dvec2(step60Pos.x - boxInitPos.x, step60Pos.z - boxInitPos.z));
        const double restDelta = glm::length(step60Pos - step59Pos);
        std::cout << "  +/-12,000m box lateralDrift=" << lateralDrift
                  << " m, step59->60 jitter=" << restDelta
                  << " m, finalY=" << step60Pos.y << "\n";
        ok &= Check(lateralDrift < 1e-4, "Dynamic box at +/-12,000m has lateral drift < 1e-4 m");
        ok &= Check(restDelta < 1e-4, "Dynamic box resting jitter < 1e-4 m");

        // Raycast at +/-12,000 m offset (missing the box, hitting the exact floor top face)
        const glm::dvec3 rayOrigin(12005.123456, 510.0, -11994.876544);
        const glm::dvec3 expectedHit(12005.123456, 501.0, -11994.876544);
        Kite::RayCastHitD rayHit;
        const bool hitFloor = physicsScene.CastRayD(rayOrigin, glm::vec3(0.0f, -1.0f, 0.0f), 20.0, rayHit);
        const double rayErr = hitFloor ? glm::length(rayHit.Position - expectedHit) : 999.0;
        std::cout << "  +/-12,000m CastRayD error=" << rayErr << " m\n";
        ok &= Check(hitFloor && rayErr < 1e-4, "CastRayD at +/-12,000m achieves < 1e-4 m error");

        // CharacterController at (-12000, 100, +12000)
        Kite::BodyDesc ccFloorDesc;
        ccFloorDesc.Shape.Kind = Kite::PhysicsShapeKind::Box;
        ccFloorDesc.Shape.HalfExtent = glm::vec3(20.0f, 1.0f, 20.0f);
        ccFloorDesc.IsDynamic = false;
        ccFloorDesc.PositionD = glm::dvec3(-12000.0, 99.0, 12000.0);
        ccFloorDesc.UseDoublePosition = true;
        physicsScene.CreateBody(ccFloorDesc);
        physicsScene.OptimizeBroadPhase();

        Kite::CharacterControllerSettings ccSettings;
        ccSettings.EnableInnerBody = false;
        const glm::dvec3 ccStart(-12000.125, 100.05, 12000.375);
        Kite::CharacterController cc(physicsScene, ccStart, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), ccSettings);
        for (int i = 0; i < 20; ++i) {
            cc.Update(1.0f / 60.0f);
        }
        const glm::dvec3 ccFinal = cc.GetPositionD();
        const double ccErrXZ = glm::length(glm::dvec2(ccFinal.x - ccStart.x, ccFinal.z - ccStart.z));
        std::cout << "  +/-12,000m CharacterController XZ error=" << ccErrXZ << " m, onGround=" << cc.IsOnGround() << "\n";
        ok &= Check(cc.IsOnGround() && ccErrXZ < 1e-4, "CharacterController at +/-12,000m stands grounded with < 1e-4 m XZ error");

        return ok;
    }

    bool TestCharacterControllerNoSlideOnWalkableSlope() {
        std::cout << "[Test] CharacterControllerNoSlideOnWalkableSlope...\n";
        bool ok = true;

        Kite::PhysicsSettings settings;
        settings.Gravity = glm::vec3(0.0f, -19.62f, 0.0f);
        Kite::PhysicsScene physicsScene(settings);

        // 16-degree ramp matching LyraAniGym's SlopeRamp (+16 deg around +X tilts +Z downward).
        Kite::BodyDesc rampDesc;
        rampDesc.Shape.Kind = Kite::PhysicsShapeKind::Box;
        rampDesc.Shape.HalfExtent = glm::vec3(2.0f, 0.12f, 3.25f);
        rampDesc.IsDynamic = false;
        rampDesc.Position = glm::vec3(0.0f, 0.65f, 0.0f);
        rampDesc.Rotation = glm::normalize(glm::quat(0.990268f, 0.139173f, 0.0f, 0.0f));
        ok &= Check(!physicsScene.CreateBody(rampDesc).IsInvalid(), "Created 16-degree slope ramp");

        // Static stair landing step (top face at y = 0.90, front edge at z = 1.20).
        Kite::BodyDesc stairDesc;
        stairDesc.Shape.Kind = Kite::PhysicsShapeKind::Box;
        stairDesc.Shape.HalfExtent = glm::vec3(2.0f, 0.45f, 1.2f);
        stairDesc.IsDynamic = false;
        stairDesc.Position = glm::vec3(10.0f, 0.45f, 0.0f);
        ok &= Check(!physicsScene.CreateBody(stairDesc).IsInvalid(), "Created stair landing step");

        physicsScene.OptimizeBroadPhase();

        Kite::CharacterControllerSettings ccSettings;
        ccSettings.Radius = 0.35f;
        ccSettings.HalfHeight = 0.55f;
        ccSettings.MaxSlopeAngle = 0.872665f;
        ccSettings.StepOffset = 0.35f;
        ccSettings.Gravity = glm::vec3(0.0f, -19.62f, 0.0f);
        ccSettings.EnableInnerBody = false;

        // Test A: Standing still on the 16-degree ramp for 2.0 seconds.
        Kite::CharacterController rampCC(physicsScene, glm::dvec3(0.0, 0.90, 0.0), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), ccSettings);
        for (int i = 0; i < 20; ++i) {
            rampCC.Update(1.0f / 60.0f);
        }
        const glm::vec3 rampSettled = rampCC.GetPosition();
        for (int i = 0; i < 120; ++i) {
            rampCC.Update(1.0f / 60.0f);
        }
        const glm::vec3 rampFinal = rampCC.GetPosition();
        const float rampDriftXZ = glm::length(glm::vec2(rampFinal.x - rampSettled.x, rampFinal.z - rampSettled.z));
        std::cout << "  16-deg ramp idle driftXZ=" << rampDriftXZ << " m, dY=" << (rampFinal.y - rampSettled.y)
                  << " m, onGround=" << rampCC.IsOnGround() << "\n";
        ok &= Check(rampCC.IsOnGround() && rampDriftXZ < 1e-3f,
                    "CharacterController stands still on 16-deg ramp without sliding");

        // Test B: Walking down the 16-degree ramp stays snapped to the ground.
        rampCC.SetTargetVelocity(glm::vec3(0.0f, 0.0f, 2.5f));
        for (int i = 0; i < 20; ++i) {
            rampCC.Update(1.0f / 60.0f);
        }
        const glm::vec3 rampWalked = rampCC.GetPosition();
        std::cout << "  16-deg ramp walk-down dZ=" << (rampWalked.z - rampFinal.z)
                  << " m, dY=" << (rampWalked.y - rampFinal.y)
                  << " m, onGround=" << rampCC.IsOnGround() << "\n";
        ok &= Check(rampCC.IsOnGround() && rampWalked.y < rampFinal.y - 0.1f,
                    "CharacterController stays grounded while walking down 16-deg ramp");

        // Test C: Standing still on stair edge (capsule center 8 cm inside edge, rim overhanging 27 cm).
        Kite::CharacterController edgeCC(physicsScene, glm::dvec3(10.0, 0.95, 1.12), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), ccSettings);
        for (int i = 0; i < 20; ++i) {
            edgeCC.Update(1.0f / 60.0f);
        }
        const glm::vec3 edgeSettled = edgeCC.GetPosition();
        for (int i = 0; i < 120; ++i) {
            edgeCC.Update(1.0f / 60.0f);
        }
        const glm::vec3 edgeFinal = edgeCC.GetPosition();
        const float edgeDriftXZ = glm::length(glm::vec2(edgeFinal.x - edgeSettled.x, edgeFinal.z - edgeSettled.z));
        std::cout << "  stair edge idle driftXZ=" << edgeDriftXZ << " m, dY=" << (edgeFinal.y - edgeSettled.y)
                  << " m, onGround=" << edgeCC.IsOnGround() << "\n";
        ok &= Check(edgeCC.IsOnGround() && edgeDriftXZ < 1e-3f,
                    "CharacterController stands still on stair edge without sliding");

        return ok;
    }

} // namespace

int main() {
    Kite::JobSystem::Init(0);
    bool ok = true;

    ok &= TestDoubleOverloadsNearOrigin();
    ok &= TestFarOriginDoublePrecisionQualification();
    ok &= TestCharacterControllerNoSlideOnWalkableSlope();

    Kite::PhysicsEngine::Shutdown();
    Kite::JobSystem::Shutdown();
    Kite::MemoryTelemetryRegistry::Get().Shutdown();
    Kite::Log::Shutdown();

    if (!ok) {
        std::cerr << "KiteM29DDoublePrecisionTests: FAIL\n";
        return 1;
    }
    std::cout << "KiteM29DDoublePrecisionTests: PASS\n";
    return 0;
}
