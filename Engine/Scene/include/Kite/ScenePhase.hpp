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
#include <Kite/Types.hpp>
#include <Kite/Timestep.hpp>
#include <array>
#include <string_view>

namespace Kite {

    struct FixedTickContext {
        uint64_t TickIndex = 0;
        Timestep FixedDt{0.0f};
        uint64_t SessionGeneration = 0;
        uint64_t DiscontinuityEpoch = 0;
    };

    enum class SimulationPhase : uint8_t {
        None = 0,
        FrameScripts,          // Frame gameplay OnUpdate (simulation-frame dt)
        FixedControls,         // Apply tick commands, OnFixedUpdate, pre-physics controller updates
        Physics,               // PhysicsScene::Step(fixedDt)
        PostStepSync,          // RigidBody & Character transform synchronization, telemetry readback
        AnimationVFX,          // Animator & VFX particle updates, intermediate world transform completion
        LatePresentation       // OnLateUpdate, final world transforms, spatial audio sync, camera/UI
    };

    struct SimulationPhaseTiming {
        uint64_t Invocations = 0;
        uint64_t TotalNanoseconds = 0;
    };

    using SimulationPhaseTimings = std::array<SimulationPhaseTiming,
        static_cast<size_t>(SimulationPhase::LatePresentation) + 1>;

    inline std::string_view SimulationPhaseToString(SimulationPhase phase) {
        switch (phase) {
            case SimulationPhase::FrameScripts:     return "FrameScripts";
            case SimulationPhase::FixedControls:    return "FixedControls";
            case SimulationPhase::Physics:          return "Physics";
            case SimulationPhase::PostStepSync:     return "PostStepSync";
            case SimulationPhase::AnimationVFX:     return "AnimationVFX";
            case SimulationPhase::LatePresentation: return "LatePresentation";
            default:                                return "None";
        }
    }

}
