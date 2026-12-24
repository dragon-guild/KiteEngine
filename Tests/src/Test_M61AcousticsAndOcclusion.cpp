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

#include <Kite/AudioAcoustics.hpp>
#include <Kite/AudioComponents.hpp>
#include <Kite/AudioEngine.hpp>
#include <Kite/Components.hpp>
#include <Kite/Entity.hpp>
#include <Kite/JobSystem.hpp>
#include <Kite/PhysicsComponents.hpp>
#include <Kite/PhysicsScene.hpp>
#include <Kite/PropertyReflection.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneAudioBridge.hpp>
#include <Kite/SceneComponentCodec.hpp>
#include <Kite/ScenePhysicsBridge.hpp>
#include <Kite/Timestep.hpp>

#include <cmath>
#include <iostream>
#include <vector>

namespace {

    int g_Failures = 0;

    void Check(bool cond, const char* msg) {
        if (!cond) {
            std::cerr << "[FAIL] " << msg << "\n";
            ++g_Failures;
        }
    }

    bool Approx(float a, float b, float eps = 1e-3f) {
        return std::fabs(a - b) <= eps;
    }

    void TestReverbZoneBlendingAndReflection() {
        Kite::ReverbZoneSampleInput low{};
        low.IsSphere = false;
        low.LocalPoint = { 0.0f, 0.0f, 0.0f };
        low.HalfExtents = { 10.0f, 5.0f, 10.0f };
        low.FadeDistance = 4.0f;
        low.Priority = 1;
        low.WetMix = 0.25f;
        low.DecaySeconds = 1.2f;

        Kite::ReverbZoneSampleInput high{};
        high.IsSphere = true;
        high.LocalPoint = { 0.0f, 0.0f, 0.0f };
        high.Radius = 5.0f;
        high.FadeDistance = 2.0f;
        high.Priority = 10;
        high.WetMix = 0.7f;
        high.DecaySeconds = 3.5f;

        Check(Approx(Kite::AudioAcoustics::ComputeReverbZoneWeight(low), 1.0f), "Inside box reverb zone weight == 1");
        low.LocalPoint = { 12.0f, 0.0f, 0.0f };
        const float midW = Kite::AudioAcoustics::ComputeReverbZoneWeight(low);
        Check(midW > 0.3f && midW < 0.7f, "Fade band reverb zone weight smoothly interpolates");
        low.LocalPoint = { 20.0f, 0.0f, 0.0f };
        Check(Approx(Kite::AudioAcoustics::ComputeReverbZoneWeight(low), 0.0f), "Outside reverb zone weight == 0");

        low.LocalPoint = { 0.0f, 0.0f, 0.0f };
        auto blended = Kite::AudioAcoustics::BlendReverbZones({ low, high });
        Check(blended.Active && Approx(blended.WetMix, 0.7f) && Approx(blended.DecaySeconds, 3.5f),
              "Higher-priority reverb zone dominates when fully inside");

        // Partial fade blend between high and low
        high.LocalPoint = { 6.0f, 0.0f, 0.0f }; // midpoint of fade band [5..7] -> weight ~0.5
        blended = Kite::AudioAcoustics::BlendReverbZones({ low, high });
        Check(blended.WetMix > 0.26f && blended.WetMix < 0.69f, "Priority fade blends smoothly between zones");

        // Verify M25 reflection registration & codec round-trip
        {
            Kite::Scene tmpScene;
            auto rzEnt = tmpScene.CreateEntity("RZ");
            auto& rz = rzEnt.AddComponent<Kite::ReverbZoneComponent>();
            rz.Shape = Kite::ReverbZoneShape::Sphere;
            rz.Radius = 18.0f;
            rz.WetMix = 0.6f;
            rz.TargetBus = "Ambience";
            Kite::ComponentPropertyTree tree{};
            Kite::ComponentWriteContext wctx{ tmpScene.GetRegistry(), static_cast<entt::entity>(rzEnt) };
            Check(Kite::SceneComponentCodec::WriteComponentTree(wctx, "ReverbZoneComponent", tree),
                  "ReverbZoneComponent WriteComponentTree succeeds");
            const auto* desc = Kite::ReflectionRegistry::Get().FindType("ReverbZoneComponent");
            Check(desc != nullptr, "ReverbZoneComponent registered in ReflectionRegistry");
        }
    }

    void TestJoltOcclusionObstructionAndBudget() {
        Kite::AudioEngineSpecification spec{};
        spec.NoDevice = true;
        spec.HeadlessSafe = true;
        Kite::AudioEngine::Init(spec);

        Kite::Scene scene;
        Kite::PhysicsScene physics;
        Kite::SceneAudioOcclusionSettings occSet{};
        occSet.MaxOcclusionQueriesPerTick = 1u;
        Kite::SceneAudioBridge::SetOcclusionSettings(scene, occSet);

        auto listener = scene.CreateEntity("Listener");
        listener.GetComponent<Kite::TransformComponent>().Translation = { 0.0f, 1.5f, 0.0f };
        listener.RecomputeWorldTransform();
        listener.AddComponent<Kite::AudioListenerComponent>();

        auto src1 = scene.CreateEntity("Src1");
        src1.GetComponent<Kite::TransformComponent>().Translation = { 0.0f, 1.5f, -10.0f };
        src1.RecomputeWorldTransform();
        auto& a1 = src1.AddComponent<Kite::AudioSourceComponent>();
        a1.OcclusionEnabled = true;
        a1.OcclusionGain = 0.25f;
        a1.OcclusionLpfHz = 900.0f;
        a1.OcclusionSmoothing = 12.0f;
        a1.MaxDistance = 50.0f;

        auto src2 = scene.CreateEntity("Src2");
        src2.GetComponent<Kite::TransformComponent>().Translation = { 5.0f, 1.5f, -10.0f };
        src2.RecomputeWorldTransform();
        auto& a2 = src2.AddComponent<Kite::AudioSourceComponent>();
        a2.OcclusionEnabled = true;
        a2.MaxDistance = 50.0f;

        // Place a solid Jolt wall between Listener and Src1
        auto wall = scene.CreateEntity("Wall");
        wall.GetComponent<Kite::TransformComponent>().Translation = { 0.0f, 1.5f, -5.0f };
        wall.RecomputeWorldTransform();
        auto& rb = wall.AddComponent<Kite::RigidBody3D>();
        rb.MotionType = Kite::BodyMotionType::Static;
        auto& col = wall.AddComponent<Kite::CollisionShape3D>();
        col.ShapeType = Kite::CollisionShapeType::Box;
        col.HalfExtent = { 3.0f, 3.0f, 0.5f };

        Kite::ScenePhysicsBridge::CreateBodyForEntity(scene, static_cast<entt::entity>(wall), &physics);
        physics.Step(1.0f / 60.0f);

        for (int i = 0; i < 40; ++i) {
            Kite::SceneAudioBridge::OnUpdate(scene, Kite::Timestep(1.0f / 60.0f), &physics);
            Check(Kite::SceneAudioBridge::GetLastTickOcclusionQueryCount(scene) <= 1u,
                  "Occlusion raycast count respects MaxOcclusionQueriesPerTick budget");
        }

        const auto& c1 = src1.GetComponent<Kite::AudioSourceComponent>();
        Check(c1.IsOccluded && c1.OcclusionAmount >= 0.99f, "Src1 occluded behind Jolt wall");
        Check(c1.CurrentOcclusionFactor < 0.35f, "Src1 smoothed gain attenuated toward OcclusionGain");
        Check(c1.CurrentOcclusionLpfHz < 1600.0f, "Src1 smoothed LPF attenuated toward OcclusionLpfHz");

        // Remove wall and verify smooth recovery
        Kite::ScenePhysicsBridge::TeardownEntityPhysics(scene, static_cast<entt::entity>(wall), &physics);
        scene.DestroyEntity(wall);
        physics.Step(1.0f / 60.0f);
        for (int i = 0; i < 60; ++i) {
            Kite::SceneAudioBridge::OnUpdate(scene, Kite::Timestep(1.0f / 60.0f), &physics);
        }
        Check(!c1.IsOccluded && c1.CurrentOcclusionFactor > 0.95f && c1.CurrentOcclusionLpfHz > 18000.0f,
              "Src1 recovers smoothly once wall is removed");

        Kite::AudioEngine::Shutdown();
    }

    void TestDopplerAndVirtualization() {
        const glm::vec3 lPos{ 0.0f, 0.0f, 0.0f };
        const glm::vec3 sPos{ 0.0f, 0.0f, -20.0f };
        const float pStill = Kite::AudioAcoustics::ComputeDopplerPitch(lPos, { 0, 0, 0 }, sPos, { 0, 0, 0 }, 1.0f);
        const float pApproach = Kite::AudioAcoustics::ComputeDopplerPitch(lPos, { 0, 0, 0 }, sPos, { 0, 0, 30.0f }, 1.0f);
        const float pRecede = Kite::AudioAcoustics::ComputeDopplerPitch(lPos, { 0, 0, 0 }, sPos, { 0, 0, -30.0f }, 1.0f);
        const float pExtreme = Kite::AudioAcoustics::ComputeDopplerPitch(lPos, { 0, 0, 0 }, sPos, { 0, 0, 1000.0f }, 1.0f);
        Check(Approx(pStill, 1.0f), "Doppler still == 1.0");
        Check(pApproach > 1.05f, "Doppler approaching > 1.0");
        Check(pRecede < 0.95f, "Doppler receding < 1.0");
        Check(pExtreme <= 2.0f && pExtreme >= 0.5f, "Doppler clamped safely to [0.5, 2.0]");

        // M22 Voice Virtualization with looping wrap & dormancy
        Kite::AudioEngineSpecification spec{};
        spec.NoDevice = true;
        spec.HeadlessSafe = true;
        Kite::AudioEngine::Init(spec);

        Kite::Scene scene;
        auto listener = scene.CreateEntity("Listener");
        listener.GetComponent<Kite::TransformComponent>().Translation = { 0.0f, 0.0f, 0.0f };
        listener.RecomputeWorldTransform();
        listener.AddComponent<Kite::AudioListenerComponent>();

        auto emitter = scene.CreateEntity("Emitter");
        emitter.GetComponent<Kite::TransformComponent>().Translation = { 0.0f, 0.0f, 80.0f }; // beyond MaxDistance=30
        emitter.RecomputeWorldTransform();
        auto& asc = emitter.AddComponent<Kite::AudioSourceComponent>();
        asc.Spatialized = true;
        asc.Loop = true;
        asc.MaxDistance = 30.0f;
        asc.VirtualizeWhenOutOfRange = true;
        asc.VirtualDurationFallbackSeconds = 2.0f;

        Kite::SceneAudioBridge::OnUpdate(scene, Kite::Timestep(0.0f), nullptr);
        Check(asc.IsVirtualized, "Out-of-range voice virtualizes");

        // Advance 2.5 seconds -> modulo 2.0s looping duration = 0.5s
        Kite::SceneAudioBridge::OnUpdate(scene, Kite::Timestep(2.5f), nullptr);
        Check(Approx(asc.VirtualPlayheadSeconds, 0.5f, 0.01f), "Virtualized looping playhead wraps accurately");

        // Move back inside MaxDistance -> resumes
        emitter.GetComponent<Kite::TransformComponent>().Translation = { 0.0f, 0.0f, 10.0f };
        emitter.RecomputeWorldTransform();
        Kite::SceneAudioBridge::OnUpdate(scene, Kite::Timestep(0.0f), nullptr);
        Check(!asc.IsVirtualized, "Re-entering MaxDistance de-virtualizes voice");

        // Dormancy forces virtualization even inside MaxDistance
        Kite::SceneAudioBridge::OnEntityDormancyChanged(scene, static_cast<entt::entity>(emitter), true);
        Check(asc.IsVirtualized && asc.IsDormantAudio, "M22 dormancy virtualizes voice");
        Kite::SceneAudioBridge::OnEntityDormancyChanged(scene, static_cast<entt::entity>(emitter), false);
        Kite::SceneAudioBridge::OnUpdate(scene, Kite::Timestep(0.0f), nullptr);
        Check(!asc.IsVirtualized, "Clearing dormancy resumes voice");

        Kite::AudioEngine::Shutdown();
    }

} // namespace

int main() {
    TestReverbZoneBlendingAndReflection();
    TestJoltOcclusionObstructionAndBudget();
    TestDopplerAndVirtualization();

    if (Kite::JobSystem::IsInitialized()) {
        Kite::JobSystem::Shutdown();
    }
    if (g_Failures == 0) {
        std::cout << "[PASS] KiteM61AcousticsAndOcclusionTests (Wave 3)\n";
        return 0;
    }
    std::cerr << "[FAIL] KiteM61AcousticsAndOcclusionTests failures=" << g_Failures << "\n";
    return 1;
}
