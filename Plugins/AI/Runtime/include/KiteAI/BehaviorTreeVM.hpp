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
#include <KiteAI/BehaviorTreeTypes.hpp>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace KiteAI {

struct BBSlotValue {
    BBKeyType Type = BBKeyType::Float;
    bool BoolVal = false;
    std::int32_t IntVal = 0;
    float FloatVal = 0.0f;
    float Vec3Val[3]{0.0f, 0.0f, 0.0f};
    std::uint64_t EntityVal = 0u;
    std::uint32_t StringValOffset = 0u;
};

struct BlackboardState {
    const CompiledBehaviorTree* Tree = nullptr;
    std::vector<BBSlotValue> Slots;

    void InitFromTree(const CompiledBehaviorTree& tree);
    void ResetDefaults() noexcept;

    std::uint32_t FindKey(const char* name) const noexcept;
    bool GetBool(std::uint32_t idx, bool fallback = false) const noexcept;
    void SetBool(std::uint32_t idx, bool v) noexcept;
    std::int32_t GetInt(std::uint32_t idx, std::int32_t fallback = 0) const noexcept;
    void SetInt(std::uint32_t idx, std::int32_t v) noexcept;
    float GetFloat(std::uint32_t idx, float fallback = 0.0f) const noexcept;
    void SetFloat(std::uint32_t idx, float v) noexcept;
    bool GetVec3(std::uint32_t idx, float out3[3]) const noexcept;
    void SetVec3(std::uint32_t idx, const float v3[3]) noexcept;
    std::uint64_t GetEntity(std::uint32_t idx, std::uint64_t fallback = 0u) const noexcept;
    void SetEntity(std::uint32_t idx, std::uint64_t v) noexcept;
};

struct BTNodeRuntimeState {
    float Timer = 0.0f;
    float CooldownRemaining = 0.0f;
    std::int32_t LoopCounter = 0;
    std::uint32_t ActiveChildOffset = 0u;
    std::uint8_t WasRunning = 0u;
};

struct BTExecutionCallbacks {
    void* User = nullptr;
    void (*OnUpdatePerception)(void* user, const BTNodePOD& node, float dt) = nullptr;
    void (*OnRunEQS)(void* user, const BTNodePOD& node, BlackboardState& bb) = nullptr;
    BTStatus (*OnMoveTo)(void* user, const BTNodePOD& node, BlackboardState& bb, float dt, float elapsed) = nullptr;
    BTStatus (*OnFollowSplinePatrol)(void* user, const BTNodePOD& node, BlackboardState& bb, float dt) = nullptr;
    BTStatus (*OnFaceTarget)(void* user, const BTNodePOD& node, BlackboardState& bb, float dt) = nullptr;
    BTStatus (*OnInvestigate)(void* user, const BTNodePOD& node, BlackboardState& bb, float dt, float elapsed) = nullptr;
    BTStatus (*OnEmitAction)(void* user, const BTNodePOD& node, const char* actionName, BlackboardState& bb) = nullptr;
};

class BehaviorTreeVM {
public:
    void Bind(const CompiledBehaviorTree* tree, BlackboardState* blackboard);
    void Reset() noexcept;
    BTStatus Tick(float dt, const BTExecutionCallbacks& callbacks) noexcept;

    std::uint32_t GetActivePathDepth() const noexcept { return m_ActivePathDepth; }
    std::uint32_t FormatActivePath(char* outBuf, std::uint32_t bufBytes) const noexcept;

private:
    BTStatus TickNode(std::uint32_t nodeIdx, float dt, const BTExecutionCallbacks& callbacks,
                      std::uint32_t depth) noexcept;
    void PushActiveNode(std::uint32_t depth, std::uint32_t nodeIdx) noexcept;
    bool EvaluateCondition(const BTNodePOD& node) const noexcept;
    void TickNodeServices(const BTNodePOD& node, float dt, const BTExecutionCallbacks& callbacks) noexcept;

    const CompiledBehaviorTree* m_Tree = nullptr;
    BlackboardState* m_Blackboard = nullptr;
    std::vector<BTNodeRuntimeState> m_NodeStates;
    std::uint32_t m_ActivePathIndices[kMaxActivePathDepth]{};
    std::uint32_t m_ActivePathDepth = 0u;
};

bool ParseBehaviorTreeAssetText(std::string_view text, CompiledBehaviorTree& outTree, std::string& outError);
std::string SerializeBehaviorTreeAssetText(const CompiledBehaviorTree& tree);
bool SerializeBehaviorTreeBinary(const CompiledBehaviorTree& tree, std::vector<std::uint8_t>& outBytes);
bool DeserializeBehaviorTreeBinary(const std::uint8_t* data, std::size_t size,
                                   CompiledBehaviorTree& outTree, std::string& outError);

} // namespace KiteAI
