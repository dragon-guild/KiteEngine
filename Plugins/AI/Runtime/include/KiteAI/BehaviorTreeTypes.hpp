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
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace KiteAI {

inline constexpr std::uint32_t kBhtrMagic = 0x52544842u; // "BHTR"
inline constexpr std::uint32_t kBhtrVersion = 1u;
inline constexpr std::uint32_t kInvalidNodeIndex = UINT32_MAX;
inline constexpr std::uint32_t kInvalidKeyIndex = UINT32_MAX;
inline constexpr std::uint32_t kMaxActivePathDepth = 16u;

enum class BTStatus : std::uint8_t {
    Success = 0,
    Failure = 1,
    Running = 2
};

enum class BBKeyType : std::uint8_t {
    Bool = 0,
    Int = 1,
    Float = 2,
    Vec3 = 3,
    Entity = 4,
    String = 5
};

enum class BTNodeKind : std::uint8_t {
    Selector = 0,
    Sequence = 1,
    Parallel = 2,
    BlackboardCondition = 3,
    Cooldown = 4,
    Inverter = 5,
    TimeLimit = 6,
    Loop = 7,
    UpdatePerception = 8,
    RunEQS = 9,
    MoveTo = 10,
    FollowSplinePatrol = 11,
    Wait = 12,
    FaceTarget = 13,
    Investigate = 14,
    EmitAction = 15,
    SetBlackboard = 16
};

enum class BBCompareOp : std::uint8_t {
    IsTrue = 0,
    IsFalse = 1,
    Equals = 2,
    NotEquals = 3,
    GreaterThan = 4,
    LessThan = 5,
    EntityValid = 6
};

enum class ParallelPolicy : std::uint8_t {
    RequireAll = 0,
    RequireOne = 1
};

struct BTBlackboardKeyDef {
    std::uint32_t NameOffset = 0u;
    BBKeyType Type = BBKeyType::Float;
    std::uint8_t Reserved[3]{};
    bool DefaultBool = false;
    std::int32_t DefaultInt = 0;
    float DefaultFloat = 0.0f;
    float DefaultVec3[3]{0.0f, 0.0f, 0.0f};
    std::uint64_t DefaultEntity = 0u;
    std::uint32_t DefaultStringOffset = 0u;
};

struct BTNodePOD {
    BTNodeKind Kind = BTNodeKind::Wait;
    std::uint8_t OpOrPolicy = 0u; // BBCompareOp / ParallelPolicy / UseNetwork flag
    std::uint16_t Flags = 0u;     // bit 0: spline from agent, bit 1: set bool true, etc.
    std::uint32_t NameOffset = 0u;
    std::uint32_t FirstChild = 0u;
    std::uint32_t ChildCount = 0u;
    std::uint32_t FirstService = 0u;
    std::uint32_t ServiceCount = 0u;
    std::uint32_t KeyIndex = kInvalidKeyIndex;
    std::uint32_t OutKeyIndex = kInvalidKeyIndex;
    std::uint32_t ParamStringOffset = 0u;
    float FloatParam0 = 0.0f; // Duration / Cooldown / Interval / AcceptanceRadius / CompareFloat
    float FloatParam1 = 0.0f; // Timeout / SpeedHint
    std::int32_t IntParam0 = 0; // Loop count / CompareInt
};

struct CompiledBehaviorTree {
    std::uint32_t Version = kBhtrVersion;
    std::uint32_t NameOffset = 0u;
    std::uint32_t RootNodeIndex = kInvalidNodeIndex;
    std::vector<BTBlackboardKeyDef> BlackboardKeys;
    std::vector<BTNodePOD> Nodes;
    std::vector<std::uint32_t> ChildIndices;
    std::vector<std::uint32_t> ServiceIndices;
    std::string StringTable;

    bool IsValid() const noexcept {
        return RootNodeIndex != kInvalidNodeIndex && RootNodeIndex < Nodes.size();
    }

    const char* Str(std::uint32_t offset) const noexcept {
        return (offset < StringTable.size()) ? (StringTable.c_str() + offset) : "";
    }

    std::uint32_t FindKeyIndex(const char* name) const noexcept;
};

} // namespace KiteAI
