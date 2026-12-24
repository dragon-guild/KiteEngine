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
#include <cstdint>
#include <string>

// C-ABI bridge exported by AIRuntime
extern "C" {
bool kite_ai_agent_set_inline_bt(void* agentPtr, const char* text, std::uint32_t len) noexcept;
void kite_ai_agent_set_patrol(void* agentPtr, std::uint64_t splineUUID, std::uint32_t mode, float speedScale) noexcept;
void kite_ai_agent_tick_now(void* agentPtr, float dt) noexcept;
std::uint32_t kite_ai_agent_get_active_path(const void* agentPtr, char* outBuf, std::uint32_t bufBytes) noexcept;
std::uint32_t kite_ai_agent_get_bb_count(const void* agentPtr) noexcept;
bool kite_ai_agent_get_bb_entry(const void* agentPtr, std::uint32_t idx,
                                char* outName, std::uint32_t nameBytes,
                                std::uint32_t* outType, float* outFloat,
                                bool* outBool, std::uint64_t* outEntity) noexcept;
std::uint64_t kite_ai_agent_get_current_spline(const void* agentPtr) noexcept;
std::uint32_t kite_ai_agent_get_bt_path(const void* agentPtr, char* outBuf, std::uint32_t cap) noexcept;
void kite_ai_agent_set_bt_path(void* agentPtr, const char* path) noexcept;
bool* kite_ai_agent_enabled_ptr(void* agentPtr) noexcept;
float* kite_ai_agent_speed_scale_ptr(void* agentPtr) noexcept;

bool kite_ai_agent_get_move_goal(const void* agentPtr, float outGoal3[3]) noexcept;
void kite_ai_agent_get_patrol_info(const void* agentPtr, std::uint64_t* outSpline,
                                   std::uint32_t* outMode, float* outDist,
                                   float* outSpeedScale) noexcept;
void kite_ai_perception_get_state(const void* percPtr, float* outSightRange, float* outSightFov,
                                  float* outHearingRange, float* outMemorySec,
                                  float* outAwareness, std::uint64_t* outTargetEntity,
                                  float outLastKnown3[3]) noexcept;
void kite_ai_perception_set_ranges(void* percPtr, float sightRange, float sightFovDeg,
                                   float hearingRange, float memorySec) noexcept;
void kite_ai_stimulus_get_state(const void* stimPtr, std::uint32_t* outTeamId,
                                float* outVisScale, float* outNoiseRadius,
                                bool* outDetectSight, bool* outDetectHear) noexcept;
void kite_ai_stimulus_set_state(void* stimPtr, std::uint32_t teamId,
                                float visScale, float noiseRadius,
                                bool detectSight, bool detectHear) noexcept;
std::uint32_t kite_ai_eqs_get_candidates(const void* eqsPtr, float* outPos3Array,
                                         float* outScoreArray, std::uint32_t maxCount) noexcept;
void kite_ai_eqs_get_config(const void* eqsPtr, std::uint32_t* outGenerator,
                            float* outRadius, std::uint32_t* outCount,
                            float* outPreferredDist) noexcept;
void kite_ai_eqs_set_config(void* eqsPtr, std::uint32_t generator,
                            float radius, std::uint32_t count,
                            float preferredDist) noexcept;
}

namespace KiteAI::Editor {

inline constexpr const char* kAIPanelId = "kite.ai/DebugPanel";
inline constexpr const char* kAIIconName = "kite.ai/brain";
inline constexpr const char* kAIIconRelPath = "Resources/Icons/ai_brain.svg";
inline constexpr const char* kAIOverlayToolId = "kite.ai/DebugOverlayTool";
inline constexpr const char* kAIAgentTemplateId = "kite.ai/agent";

struct AIOverlayFlags {
    std::uint8_t ShowSightCones = 0u;
    std::uint8_t ShowHearingRings = 0u;
    std::uint8_t ShowPatrolPath = 0u;
    std::uint8_t ShowEQSCandidates = 0u;

    bool AnyEnabled() const noexcept {
        return ShowSightCones != 0u || ShowHearingRings != 0u ||
               ShowPatrolPath != 0u || ShowEQSCandidates != 0u;
    }
};

extern const Kite::SDK::EditorServices* EditorSvc;
extern const Kite::SDK::RuntimeServices* RuntimeSvc;
extern const Kite::SDK::EditorPanelService* PanelSvc;
extern const Kite::SDK::EditorViewportToolService* ViewportToolsSvc;
extern std::uint64_t EditorOwner;
extern AIOverlayFlags OverlayFlags;

std::string FormatEntityLabel(std::uint64_t sceneId, std::uint64_t entityUUID);

void DrawAIDebugPanel(void* user, const Kite::SDK::EditorPanelContextPOD* ctx);
void DrawAIAgentInspector(void* user, Kite::SDK::EntityRef entity, void* value);
void DrawAIPerceptionInspector(void* user, Kite::SDK::EntityRef entity, void* value);
void DrawAIStimulusInspector(void* user, Kite::SDK::EntityRef entity, void* value);
void DrawAIEQSInspector(void* user, Kite::SDK::EntityRef entity, void* value);

bool AIOverlayIsActive(void* user, std::uint64_t sceneId, std::uint64_t selectedEntityUUID);
bool AIOverlayWantsCapture(void* user, std::uint64_t sceneId, const Kite::SDK::ViewportMouseStatePOD* mouse);
bool AIOverlayOnEvent(void* user, std::uint64_t sceneId, std::uint64_t selectedEntityUUID,
                      const Kite::SDK::ViewportMouseStatePOD* mouse);
void AIOverlayOnDraw(void* user, std::uint64_t sceneId, std::uint64_t selectedEntityUUID,
                     const Kite::SDK::ViewportMouseStatePOD* mouse);

} // namespace KiteAI::Editor
