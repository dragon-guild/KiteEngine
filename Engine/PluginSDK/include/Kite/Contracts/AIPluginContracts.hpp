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
#include <Kite/SDK/CoreTypes.hpp>
#include <cstdint>
#include <type_traits>

namespace Kite::SDK::Contracts {

inline constexpr const char* kAIPerceptionInterfaceV1 = "kite.ai.perception/v1";
inline constexpr const char* kAIAgentInterfaceV1 = "kite.ai.agent/v1";

inline constexpr const char* kAITargetSpottedTopic = "ai.perception.target_spotted";
inline constexpr const char* kAITargetLostTopic = "ai.perception.target_lost";
inline constexpr const char* kAIActionTriggeredTopic = "ai.agent.action_triggered";

enum class AIAlertState : std::uint32_t {
    Unaware = 0,
    Suspicious = 1,
    Alerted = 2
};

struct AIThreatStateV1 {
    std::uint32_t StructSize;
    std::uint32_t Version;
    std::uint8_t HasTarget;
    std::uint8_t HasLineOfSight;
    std::uint8_t Reserved[2];
    AIAlertState AlertState;
    std::uint64_t TargetEntityUUID;
    float Awareness;
    float LastKnownPos[3];
    float MemoryRemainingSec;
};
static_assert(std::is_standard_layout_v<AIThreatStateV1> &&
              std::is_trivially_copyable_v<AIThreatStateV1>);

struct AIPerceptionEventV1 {
    std::uint32_t StructSize;
    std::uint32_t Version;
    std::uint64_t SceneId;
    std::uint64_t AgentEntityUUID;
    std::uint64_t TargetEntityUUID;
    std::uint32_t StimulusKind; // 0 = Sight, 1 = Hearing, 2 = Damage
    float Awareness;
    float Position[3];
};
static_assert(std::is_standard_layout_v<AIPerceptionEventV1> &&
              std::is_trivially_copyable_v<AIPerceptionEventV1>);

struct AIActionEventV1 {
    std::uint32_t StructSize;
    std::uint32_t Version;
    std::uint64_t SceneId;
    std::uint64_t AgentEntityUUID;
    std::uint64_t TargetEntityUUID;
    char ActionName[64];
    float Position[3];
};
static_assert(std::is_standard_layout_v<AIActionEventV1> &&
              std::is_trivially_copyable_v<AIActionEventV1>);

struct AIPerceptionInterfaceV1 {
    std::uint32_t StructSize;
    std::uint32_t Version;
    void* User;
    bool (*ReportNoiseStimulus)(void* user, std::uint64_t sceneId, std::uint64_t sourceEntityUUID,
                                const float* worldPos3, float loudness, std::uint32_t tagHash);
    bool (*ReportDamageStimulus)(void* user, std::uint64_t sceneId, std::uint64_t victimEntityUUID,
                                 std::uint64_t instigatorEntityUUID, const float* worldPos3, float amount);
    bool (*QueryThreatState)(void* user, std::uint64_t sceneId, std::uint64_t agentEntityUUID,
                             AIThreatStateV1* outThreatState);
};
static_assert(std::is_standard_layout_v<AIPerceptionInterfaceV1> &&
              std::is_trivially_copyable_v<AIPerceptionInterfaceV1>);

struct AIAgentInterfaceV1 {
    std::uint32_t StructSize;
    std::uint32_t Version;
    void* User;
    bool (*GetBlackboardFloat)(void* user, std::uint64_t sceneId, std::uint64_t agentEntityUUID,
                               const char* keyName, float* outValue);
    bool (*SetBlackboardFloat)(void* user, std::uint64_t sceneId, std::uint64_t agentEntityUUID,
                               const char* keyName, float value);
    bool (*GetBlackboardBool)(void* user, std::uint64_t sceneId, std::uint64_t agentEntityUUID,
                              const char* keyName, bool* outValue);
    bool (*SetBlackboardBool)(void* user, std::uint64_t sceneId, std::uint64_t agentEntityUUID,
                              const char* keyName, bool value);
    bool (*GetBlackboardVec3)(void* user, std::uint64_t sceneId, std::uint64_t agentEntityUUID,
                              const char* keyName, float* outVec3);
    bool (*SetBlackboardVec3)(void* user, std::uint64_t sceneId, std::uint64_t agentEntityUUID,
                              const char* keyName, const float* vec3);
    bool (*GetBlackboardEntity)(void* user, std::uint64_t sceneId, std::uint64_t agentEntityUUID,
                                const char* keyName, std::uint64_t* outEntityUUID);
    bool (*SetBlackboardEntity)(void* user, std::uint64_t sceneId, std::uint64_t agentEntityUUID,
                                const char* keyName, std::uint64_t entityUUID);
    bool (*RequestGoalMove)(void* user, std::uint64_t sceneId, std::uint64_t agentEntityUUID,
                            const float* targetPos3);
    bool (*PauseBehaviorTree)(void* user, std::uint64_t sceneId, std::uint64_t agentEntityUUID,
                              bool paused);
    std::uint32_t (*GetActiveNodePath)(void* user, std::uint64_t sceneId, std::uint64_t agentEntityUUID,
                                       char* outPath, std::uint32_t bufferBytes);
};
static_assert(std::is_standard_layout_v<AIAgentInterfaceV1> &&
              std::is_trivially_copyable_v<AIAgentInterfaceV1>);

} // namespace Kite::SDK::Contracts
