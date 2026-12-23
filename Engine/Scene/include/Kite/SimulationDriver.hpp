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

#pragma once
#include <Kite/Export.hpp>
#include <Kite/Types.hpp>
#include <Kite/Timestep.hpp>
#include <Kite/SimulationClock.hpp>
#include <Kite/SimulationInput.hpp>
#include <Kite/ScenePhase.hpp>

namespace Kite {

    class Scene;
    class PhysicsScene;

    class SimulationDriver {
    public:
        KITE_API explicit SimulationDriver(float fixedTimestep = 1.0f / 60.0f);
        ~SimulationDriver() = default;

        // Advances frame: collects inputs, runs fixed ticks, and executes non-fixed phases
        KITE_API uint32_t AdvanceFrame(float rawDt, Scene& scene, PhysicsScene* physicsScene = nullptr);

        // Direct fixed tick execution with active tick input context
        KITE_API void ExecuteFixedTick(float fixedDt, Scene& scene, PhysicsScene* physicsScene);

        // Clock controls
        SimulationClock& GetClock() { return m_Clock; }
        const SimulationClock& GetClock() const { return m_Clock; }

        SimulationInputAdapter& GetInputAdapter() { return m_InputAdapter; }
        const SimulationInputAdapter& GetInputAdapter() const { return m_InputAdapter; }

        KITE_API void Pause();
        KITE_API void Resume();
        KITE_API void SetPaused(bool paused);
        KITE_API void RequestSingleStep();
        KITE_API void Reset();

        bool IsPaused() const { return m_Clock.IsPaused(); }
        void SetSpeed(float speed) { m_Clock.SetSpeed(speed); }
        float GetSpeed() const { return m_Clock.GetSpeed(); }

    private:
        SimulationClock m_Clock;
        SimulationInputAdapter m_InputAdapter;
    };

}
