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
#include <Kite/PluginSDK.hpp>
#include <Kite/Contracts/AIPluginContracts.hpp>
#include <Kite/Contracts/WorldPluginContracts.hpp>
#include <KiteAI/AIComponentData.hpp>
#include <KiteAI/BehaviorTreeVM.hpp>
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace KiteAI::Runtime {

struct SceneEntityKey {
    std::uint64_t SceneId = 0u;
    std::uint64_t EntityId = 0u;
    bool operator==(const SceneEntityKey&) const = default;
};

struct SceneEntityKeyHash {
    std::size_t operator()(const SceneEntityKey& k) const noexcept {
        return std::hash<std::uint64_t>{}(k.SceneId) ^
               (std::hash<std::uint64_t>{}(k.EntityId) * 0x9E3779B97F4A7C15ull);
    }
};

struct AgentPatrolState {
    std::uint64_t CurrentSplineUUID = 0u;
    float Distance = 0.0f;
    float Direction = 1.0f; // +1 forward, -1 reverse
    float DwellRemainingSec = 0.0f;
    std::uint32_t LastKnotIndex = UINT32_MAX;
    std::uint32_t BranchCounter = 0u;
    std::uint8_t PendingEnterFromEnd = 0u;
};

struct AgentRuntimeInstance {
    AIAgentData Data{};
    std::shared_ptr<CompiledBehaviorTree> Tree;
    BlackboardState Blackboard;
    BehaviorTreeVM VM;
    AgentPatrolState Patrol;
    std::uint32_t TickCounter = 0u;
    std::uint32_t LastIntervalTicks = 1u;
    bool SuspendedDormant = false;
    bool HasMoveGoal = false;
    std::array<float, 3> MoveGoal{0.0f, 0.0f, 0.0f};
    std::array<float, 3> LastTargetPos{0.0f, 0.0f, 0.0f};
    std::uint64_t TotalVmTicks = 0u;
    float AccumulatedDt = 0.0f;
    std::string LastActionEmitted;
};

struct AIRuntimeStats {
    std::uint64_t AgentTicks = 0u;
    std::uint64_t DormantSkips = 0u;
    std::uint64_t StaggeredSkips = 0u;
    std::uint64_t PatrolTransitions = 0u;
    std::uint64_t PerceptionRaysCast = 0u;
    std::uint64_t EQSEvaluations = 0u;
};

extern const Kite::SDK::RuntimeServices* Services;
extern const Kite::SDK::PluginBusService* BusService;
extern const Kite::SDK::NavigationService* NavService;
extern const Kite::SDK::PhysicsService* PhysicsService;
extern const Kite::SDK::AssetIOService* AssetIOService;
extern const Kite::SDK::SimulationScaleService* SimScaleService;
extern std::uint64_t Owner;

extern std::unordered_map<SceneEntityKey, AgentRuntimeInstance*, SceneEntityKeyHash> SceneAgents;
extern std::unordered_map<SceneEntityKey, AIPerceptionData*, SceneEntityKeyHash> ScenePerceptions;
extern std::unordered_map<SceneEntityKey, AIStimulusSourceData*, SceneEntityKeyHash> SceneStimulusSources;
extern std::unordered_map<SceneEntityKey, AIEnvironmentQueryData*, SceneEntityKeyHash> SceneEQS;
extern AIRuntimeStats Stats;

std::shared_ptr<CompiledBehaviorTree> LoadOrGetCachedBehaviorTree(const std::string& path);
void ClearBehaviorTreeCache();

void RegisterAgentComponent(Kite::SDK::ComponentType& outAgent);
void RegisterAIInterfaces();
void UnregisterAIInterfaces();
void TickAgent(AgentRuntimeInstance& agent, float dt);

// Hooks implemented in Wave 3 files (stubbed cleanly when absent)
void UpdatePerceptionForAgent(std::uint64_t sceneId, std::uint64_t agentEntityUUID,
                              AgentRuntimeInstance* agent, float dt);
void EvaluateEQSForAgent(std::uint64_t sceneId, std::uint64_t agentEntityUUID,
                         AgentRuntimeInstance* agent, BlackboardState& bb,
                         const BTNodePOD& node);
void EmitAIActionEvent(std::uint64_t sceneId, std::uint64_t agentEntityUUID,
                       const char* actionName, std::uint64_t targetEntityUUID,
                       const float pos3[3]);
void RegisterPerceptionComponent(Kite::SDK::ComponentType& outPerception,
                                 Kite::SDK::ComponentType& outStimulus);
void RegisterEQSComponent(Kite::SDK::ComponentType& outEQS);
void RegisterPerceptionInterface();
void UnregisterPerceptionInterface();

} // namespace KiteAI::Runtime
