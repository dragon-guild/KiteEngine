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

#include "AIRuntimeInternal.hpp"
#include <algorithm>
#include <cstring>

namespace KiteAI::Runtime {

// Wave 3 hooks (replaced cleanly when AIPerceptionSystem.cpp / AIEnvironmentQuery.cpp link in)
#if !defined(KITE_AI_HAS_PERCEPTION)
void UpdatePerceptionForAgent(std::uint64_t, std::uint64_t, AgentRuntimeInstance*, float) {}
void EmitAIActionEvent(std::uint64_t sceneId, std::uint64_t agentEntityUUID,
                       const char* actionName, std::uint64_t targetEntityUUID,
                       const float pos3[3]) {
    if (!BusService || !BusService->PublishPluginEvent || !actionName) return;
    Kite::SDK::Contracts::AIActionEventV1 ev{};
    ev.StructSize = sizeof(ev);
    ev.Version = Kite::SDK::Version;
    ev.SceneId = sceneId;
    ev.AgentEntityUUID = agentEntityUUID;
    ev.TargetEntityUUID = targetEntityUUID;
    std::strncpy(ev.ActionName, actionName, sizeof(ev.ActionName) - 1u);
    if (pos3) std::memcpy(ev.Position, pos3, sizeof(ev.Position));
    BusService->PublishPluginEvent(BusService->User, Owner, sceneId,
                                   Kite::SDK::Contracts::kAIActionTriggeredTopic, &ev, sizeof(ev));
}
void RegisterPerceptionComponent(Kite::SDK::ComponentType& outP, Kite::SDK::ComponentType& outS) { outP = {}; outS = {}; }
void RegisterPerceptionInterface() {}
void UnregisterPerceptionInterface() {}
#endif

#if !defined(KITE_AI_HAS_EQS)
void EvaluateEQSForAgent(std::uint64_t, std::uint64_t, AgentRuntimeInstance*, BlackboardState&, const BTNodePOD&) {}
void RegisterEQSComponent(Kite::SDK::ComponentType& outE) { outE = {}; }
#endif

} // namespace KiteAI::Runtime

KITE_PLUGIN_EXPORT bool kite_ai_agent_set_inline_bt(void* agentPtr, const char* text, std::uint32_t len) noexcept {
    try {
        auto* inst = static_cast<KiteAI::Runtime::AgentRuntimeInstance*>(agentPtr);
        if (!inst || !text || len == 0u) return false;
        auto tree = std::make_shared<KiteAI::CompiledBehaviorTree>();
        std::string err;
        if (!KiteAI::ParseBehaviorTreeAssetText(std::string_view(text, len), *tree, err)) return false;
        inst->Tree = std::move(tree);
        inst->Blackboard.InitFromTree(*inst->Tree);
        inst->VM.Bind(inst->Tree.get(), &inst->Blackboard);
        return true;
    } catch (...) {
        return false;
    }
}

KITE_PLUGIN_EXPORT void kite_ai_agent_set_patrol(void* agentPtr, std::uint64_t splineUUID,
                                                 std::uint32_t mode, float speedScale) noexcept {
    auto* inst = static_cast<KiteAI::Runtime::AgentRuntimeInstance*>(agentPtr);
    if (!inst) return;
    inst->Data.PatrolSplineUUID = splineUUID;
    inst->Patrol.CurrentSplineUUID = splineUUID;
    inst->Data.PatrolMode = static_cast<KiteAI::AIPatrolMode>(std::min<std::uint32_t>(mode, 4u));
    if (speedScale > 0.0f) inst->Data.SpeedScale = speedScale;
}

KITE_PLUGIN_EXPORT void kite_ai_agent_tick_now(void* agentPtr, float dt) noexcept {
    if (auto* inst = static_cast<KiteAI::Runtime::AgentRuntimeInstance*>(agentPtr)) {
        KiteAI::Runtime::TickAgent(*inst, dt);
    }
}

KITE_PLUGIN_EXPORT std::uint32_t kite_ai_agent_get_active_path(const void* agentPtr,
                                                               char* outBuf,
                                                               std::uint32_t bufBytes) noexcept {
    const auto* inst = static_cast<const KiteAI::Runtime::AgentRuntimeInstance*>(agentPtr);
    return inst ? inst->VM.FormatActivePath(outBuf, bufBytes) : 0u;
}

KITE_PLUGIN_EXPORT std::uint32_t kite_ai_agent_get_bb_count(const void* agentPtr) noexcept {
    const auto* inst = static_cast<const KiteAI::Runtime::AgentRuntimeInstance*>(agentPtr);
    return (inst && inst->Tree) ? static_cast<std::uint32_t>(inst->Tree->BlackboardKeys.size()) : 0u;
}

KITE_PLUGIN_EXPORT bool kite_ai_agent_get_bb_entry(const void* agentPtr, std::uint32_t idx,
                                                   char* outName, std::uint32_t nameBytes,
                                                   std::uint32_t* outType, float* outFloat,
                                                   bool* outBool, std::uint64_t* outEntity) noexcept {
    const auto* inst = static_cast<const KiteAI::Runtime::AgentRuntimeInstance*>(agentPtr);
    if (!inst || !inst->Tree || idx >= inst->Tree->BlackboardKeys.size()) return false;
    const auto& k = inst->Tree->BlackboardKeys[idx];
    const auto& s = inst->Blackboard.Slots[idx];
    if (outName && nameBytes > 0u) {
        const char* nm = inst->Tree->Str(k.NameOffset);
        std::strncpy(outName, nm, nameBytes - 1u);
        outName[nameBytes - 1u] = '\0';
    }
    if (outType) *outType = static_cast<std::uint32_t>(s.Type);
    if (outFloat) *outFloat = s.FloatVal;
    if (outBool) *outBool = s.BoolVal;
    if (outEntity) *outEntity = s.EntityVal;
    return true;
}

KITE_PLUGIN_EXPORT void kite_ai_get_runtime_stats(std::uint64_t* outAgentTicks,
                                                  std::uint64_t* outDormantSkips,
                                                  std::uint64_t* outStaggeredSkips,
                                                  std::uint64_t* outPatrolTransitions,
                                                  std::uint64_t* outPerceptionRays,
                                                  std::uint64_t* outEQSEvals) noexcept {
    if (outAgentTicks) *outAgentTicks = KiteAI::Runtime::Stats.AgentTicks;
    if (outDormantSkips) *outDormantSkips = KiteAI::Runtime::Stats.DormantSkips;
    if (outStaggeredSkips) *outStaggeredSkips = KiteAI::Runtime::Stats.StaggeredSkips;
    if (outPatrolTransitions) *outPatrolTransitions = KiteAI::Runtime::Stats.PatrolTransitions;
    if (outPerceptionRays) *outPerceptionRays = KiteAI::Runtime::Stats.PerceptionRaysCast;
    if (outEQSEvals) *outEQSEvals = KiteAI::Runtime::Stats.EQSEvaluations;
}

KITE_PLUGIN_EXPORT std::uint64_t kite_ai_agent_get_current_spline(const void* agentPtr) noexcept {
    const auto* inst = static_cast<const KiteAI::Runtime::AgentRuntimeInstance*>(agentPtr);
    return inst ? inst->Patrol.CurrentSplineUUID : 0u;
}

KITE_PLUGIN_EXPORT std::uint32_t kite_ai_agent_get_bt_path(const void* agentPtr, char* outBuf, std::uint32_t cap) noexcept {
    const auto* inst = static_cast<const KiteAI::Runtime::AgentRuntimeInstance*>(agentPtr);
    if (!inst) return 0u;
    const auto& p = inst->Data.BehaviorTreeAssetPath;
    if (outBuf && cap > 0u) {
        const std::uint32_t n = static_cast<std::uint32_t>(std::min<std::size_t>(p.size(), cap - 1u));
        if (n > 0u) std::memcpy(outBuf, p.data(), n);
        outBuf[n] = '\0';
    }
    return static_cast<std::uint32_t>(p.size());
}

KITE_PLUGIN_EXPORT void kite_ai_agent_set_bt_path(void* agentPtr, const char* path) noexcept {
    auto* inst = static_cast<KiteAI::Runtime::AgentRuntimeInstance*>(agentPtr);
    if (!inst) return;
    inst->Data.BehaviorTreeAssetPath = path ? path : "";
    if (!inst->Data.BehaviorTreeAssetPath.empty()) {
        if (auto tree = KiteAI::Runtime::LoadOrGetCachedBehaviorTree(inst->Data.BehaviorTreeAssetPath)) {
            inst->Tree = std::move(tree);
            inst->Blackboard.InitFromTree(*inst->Tree);
            inst->VM.Bind(inst->Tree.get(), &inst->Blackboard);
        }
    }
}

KITE_PLUGIN_EXPORT bool* kite_ai_agent_enabled_ptr(void* agentPtr) noexcept {
    auto* inst = static_cast<KiteAI::Runtime::AgentRuntimeInstance*>(agentPtr);
    return inst ? &inst->Data.Enabled : nullptr;
}

KITE_PLUGIN_EXPORT float* kite_ai_agent_speed_scale_ptr(void* agentPtr) noexcept {
    auto* inst = static_cast<KiteAI::Runtime::AgentRuntimeInstance*>(agentPtr);
    return inst ? &inst->Data.SpeedScale : nullptr;
}

KITE_PLUGIN_EXPORT bool kite_ai_agent_get_move_goal(const void* agentPtr, float outGoal3[3]) noexcept {
    const auto* inst = static_cast<const KiteAI::Runtime::AgentRuntimeInstance*>(agentPtr);
    if (!inst || !inst->HasMoveGoal || !outGoal3) return false;
    outGoal3[0] = inst->MoveGoal[0];
    outGoal3[1] = inst->MoveGoal[1];
    outGoal3[2] = inst->MoveGoal[2];
    return true;
}

KITE_PLUGIN_EXPORT void kite_ai_agent_get_patrol_info(const void* agentPtr, std::uint64_t* outSpline,
                                                      std::uint32_t* outMode, float* outDist,
                                                      float* outSpeedScale) noexcept {
    const auto* inst = static_cast<const KiteAI::Runtime::AgentRuntimeInstance*>(agentPtr);
    if (!inst) return;
    if (outSpline) *outSpline = inst->Patrol.CurrentSplineUUID != 0u ? inst->Patrol.CurrentSplineUUID : inst->Data.PatrolSplineUUID;
    if (outMode) *outMode = static_cast<std::uint32_t>(inst->Data.PatrolMode);
    if (outDist) *outDist = inst->Patrol.Distance;
    if (outSpeedScale) *outSpeedScale = inst->Data.SpeedScale;
}

KITE_PLUGIN_EXPORT void kite_ai_perception_get_state(const void* percPtr, float* outSightRange, float* outSightFov,
                                                     float* outHearingRange, float* outMemorySec,
                                                     float* outAwareness, std::uint64_t* outTargetEntity,
                                                     float outLastKnown3[3]) noexcept {
    const auto* p = static_cast<const KiteAI::AIPerceptionData*>(percPtr);
    if (!p) return;
    if (outSightRange) *outSightRange = p->SightRange;
    if (outSightFov) *outSightFov = p->HorizontalFovDeg;
    if (outHearingRange) *outHearingRange = p->HearingSensitivity;
    if (outMemorySec) *outMemorySec = p->ThreatMemoryDurationSec;
    if (outAwareness) *outAwareness = p->Awareness;
    if (outTargetEntity) *outTargetEntity = p->HasTarget ? p->TargetEntityUUID : 0u;
    if (outLastKnown3) {
        outLastKnown3[0] = p->LastKnownPos[0];
        outLastKnown3[1] = p->LastKnownPos[1];
        outLastKnown3[2] = p->LastKnownPos[2];
    }
}

KITE_PLUGIN_EXPORT void kite_ai_perception_set_ranges(void* percPtr, float sightRange, float sightFovDeg,
                                                      float hearingRange, float memorySec) noexcept {
    auto* p = static_cast<KiteAI::AIPerceptionData*>(percPtr);
    if (!p) return;
    p->SightRange = std::max(0.5f, sightRange);
    p->HorizontalFovDeg = std::clamp(sightFovDeg, 5.0f, 360.0f);
    p->HearingSensitivity = std::max(0.05f, hearingRange);
    p->ThreatMemoryDurationSec = std::max(0.1f, memorySec);
}

KITE_PLUGIN_EXPORT void kite_ai_stimulus_get_state(const void* stimPtr, std::uint32_t* outTeamId,
                                                   float* outVisScale, float* outNoiseRadius,
                                                   bool* outDetectSight, bool* outDetectHear) noexcept {
    const auto* s = static_cast<const KiteAI::AIStimulusSourceData*>(stimPtr);
    if (!s) return;
    if (outTeamId) *outTeamId = s->TeamId;
    if (outVisScale) *outVisScale = s->VisibilityScale;
    if (outNoiseRadius) *outNoiseRadius = s->DefaultNoiseRadius;
    if (outDetectSight) *outDetectSight = s->DetectableBySight;
    if (outDetectHear) *outDetectHear = s->DetectableByHearing;
}

KITE_PLUGIN_EXPORT void kite_ai_stimulus_set_state(void* stimPtr, std::uint32_t teamId,
                                                   float visScale, float noiseRadius,
                                                   bool detectSight, bool detectHear) noexcept {
    auto* s = static_cast<KiteAI::AIStimulusSourceData*>(stimPtr);
    if (!s) return;
    s->TeamId = teamId;
    s->VisibilityScale = std::max(0.05f, visScale);
    s->DefaultNoiseRadius = std::max(0.1f, noiseRadius);
    s->DetectableBySight = detectSight;
    s->DetectableByHearing = detectHear;
}

KITE_PLUGIN_EXPORT std::uint32_t kite_ai_eqs_get_candidates(const void* eqsPtr, float* outPos3Array,
                                                            float* outScoreArray, std::uint32_t maxCount) noexcept {
    const auto* e = static_cast<const KiteAI::AIEnvironmentQueryData*>(eqsPtr);
    if (!e || maxCount == 0u) return 0u;
    const std::uint32_t n = std::min<std::uint32_t>(static_cast<std::uint32_t>(e->LastCandidates.size()), maxCount);
    for (std::uint32_t i = 0u; i < n; ++i) {
        if (outPos3Array) {
            outPos3Array[i * 3u + 0u] = e->LastCandidates[i].Position[0];
            outPos3Array[i * 3u + 1u] = e->LastCandidates[i].Position[1];
            outPos3Array[i * 3u + 2u] = e->LastCandidates[i].Position[2];
        }
        if (outScoreArray) outScoreArray[i] = e->LastCandidates[i].Score;
    }
    return n;
}

KITE_PLUGIN_EXPORT void kite_ai_eqs_get_config(const void* eqsPtr, std::uint32_t* outGenerator,
                                               float* outRadius, std::uint32_t* outCount,
                                               float* outPreferredDist) noexcept {
    const auto* e = static_cast<const KiteAI::AIEnvironmentQueryData*>(eqsPtr);
    if (!e) return;
    if (outGenerator) *outGenerator = static_cast<std::uint32_t>(e->Generator);
    if (outRadius) *outRadius = e->SearchRadius;
    if (outCount) *outCount = e->SampleCount;
    if (outPreferredDist) *outPreferredDist = e->PreferredDistance;
}

KITE_PLUGIN_EXPORT void kite_ai_eqs_set_config(void* eqsPtr, std::uint32_t generator,
                                               float radius, std::uint32_t count,
                                               float preferredDist) noexcept {
    auto* e = static_cast<KiteAI::AIEnvironmentQueryData*>(eqsPtr);
    if (!e) return;
    e->Generator = static_cast<KiteAI::EQSGeneratorKind>(std::min<std::uint32_t>(generator, 3u));
    e->SearchRadius = std::clamp(radius, 2.0f, 100.0f);
    e->SampleCount = std::clamp<std::uint32_t>(count, 4u, 64u);
    e->PreferredDistance = std::max(0.5f, preferredDist);
}
