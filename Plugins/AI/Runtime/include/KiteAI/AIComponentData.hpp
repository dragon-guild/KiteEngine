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

enum class AIPatrolMode : std::uint8_t {
    Loop = 0,
    PingPong = 1,
    NetworkRoundRobin = 2,
    NetworkRandom = 3,
    NetworkClosestHeading = 4
};

enum class EQSGeneratorKind : std::uint8_t {
    Ring = 0,
    Grid = 1,
    Cover = 2,
    Spline = 3
};

struct EQSCandidateRecord {
    float Position[3]{0.0f, 0.0f, 0.0f};
    float Score = 0.0f;
    bool Valid = false;
};

struct AIAgentData {
    std::string BehaviorTreeAssetPath;
    std::uint32_t NavAgentTypeId = 0u;
    std::uint64_t PatrolSplineUUID = 0u;
    AIPatrolMode PatrolMode = AIPatrolMode::Loop;
    float SpeedScale = 1.0f;
    bool Enabled = true;
    bool Paused = false;

    // Transient runtime state
    std::uint64_t SceneId = 0u;
    std::uint64_t EntityId = 0u;
    bool Running = false;
};

struct AIPerceptionData {
    float SightRange = 22.0f;
    float PeripheralRange = 8.0f;
    float HorizontalFovDeg = 100.0f;
    float EyeHeightOffset = 1.6f;
    float AwarenessBuildRate = 1.8f;
    float AwarenessDecayRate = 0.35f;
    float HearingSensitivity = 1.0f;
    float ThreatMemoryDurationSec = 6.0f;
    std::uint32_t TeamId = 1u;

    // Transient threat state
    bool HasTarget = false;
    bool HasLineOfSight = false;
    std::uint64_t TargetEntityUUID = 0u;
    float Awareness = 0.0f;
    std::array<float, 3> LastKnownPos{0.0f, 0.0f, 0.0f};
    float MemoryRemainingSec = 0.0f;
    std::uint32_t LastAlertState = 0u;
    std::uint64_t SceneId = 0u;
    std::uint64_t EntityId = 0u;
};

struct AIStimulusSourceData {
    std::uint32_t TeamId = 0u;
    float VisibilityScale = 1.0f;
    float DefaultNoiseRadius = 10.0f;
    bool DetectableBySight = true;
    bool DetectableByHearing = true;
    std::uint64_t SceneId = 0u;
    std::uint64_t EntityId = 0u;
};

struct AIEnvironmentQueryData {
    EQSGeneratorKind Generator = EQSGeneratorKind::Cover;
    float SearchRadius = 12.0f;
    std::uint32_t SampleCount = 16u;
    float PreferredDistance = 8.0f;
    float WeightDistance = 0.35f;
    float WeightLineOfSight = 0.15f;
    float WeightCover = 0.45f;
    float WeightNavPathCost = 0.15f;
    float WeightSplineProximity = 0.05f;
    std::uint32_t LastEvalTick = 0u;
    std::array<float, 3> BestPosition{0.0f, 0.0f, 0.0f};
    bool HasBestPosition = false;
    std::vector<EQSCandidateRecord> LastCandidates;
    std::uint64_t SceneId = 0u;
    std::uint64_t EntityId = 0u;
};

} // namespace KiteAI
