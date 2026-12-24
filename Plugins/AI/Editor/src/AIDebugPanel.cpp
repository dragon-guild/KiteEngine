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

#include "AIEditorInternal.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>

namespace KiteAI::Editor {

namespace {

const char* PatrolModeLabel(std::uint32_t mode) noexcept {
    switch (mode) {
        case 0u: return "Loop";
        case 1u: return "PingPong";
        case 2u: return "NetworkRoundRobin";
        case 3u: return "NetworkRandom";
        case 4u: return "NetworkClosestHeading";
        default: return "Unknown";
    }
}

const char* BBTypeName(std::uint32_t t) noexcept {
    switch (t) {
        case 0u: return "Bool";
        case 1u: return "Int";
        case 2u: return "Float";
        case 3u: return "Vec3";
        case 4u: return "Entity";
        case 5u: return "String";
        default: return "?";
    }
}

} // namespace

std::string FormatEntityLabel(std::uint64_t sceneId, std::uint64_t entityUUID) {
    if (entityUUID == 0u) return "(none)";
    if (PanelSvc && PanelSvc->GetEntityDisplayName) {
        char buf[128]{};
        if (PanelSvc->GetEntityDisplayName(PanelSvc->User, EditorOwner, sceneId,
                                           entityUUID, buf, sizeof(buf)) ==
                Kite::SDK::EditorPanelStatus::Ok && buf[0] != '\0') {
            return std::string(buf);
        }
    }
    char fallback[32]{};
    std::snprintf(fallback, sizeof(fallback), "Entity #%llu",
                  static_cast<unsigned long long>(entityUUID));
    return std::string(fallback);
}

void DrawAIDebugPanel(void*, const Kite::SDK::EditorPanelContextPOD* ctx) {
    if (!PanelSvc || !ctx) return;

    const std::uint64_t sceneId = ctx->ActiveSceneId;
    const std::uint64_t selected = ctx->SelectedEntityUUID;

    if (PanelSvc->SectionHeader && PanelSvc->SectionHeader(PanelSvc->User, EditorOwner, "Viewport Debug Overlays", true)) {
        if (PanelSvc->Checkbox) {
            PanelSvc->Checkbox(PanelSvc->User, EditorOwner, "Sight Cones", &OverlayFlags.ShowSightCones);
            PanelSvc->Checkbox(PanelSvc->User, EditorOwner, "Hearing Rings", &OverlayFlags.ShowHearingRings);
            PanelSvc->Checkbox(PanelSvc->User, EditorOwner, "Patrol / Nav Path", &OverlayFlags.ShowPatrolPath);
            PanelSvc->Checkbox(PanelSvc->User, EditorOwner, "EQS Candidates", &OverlayFlags.ShowEQSCandidates);
        }
    }

    if (PanelSvc->Separator) PanelSvc->Separator(PanelSvc->User, EditorOwner);

    if (PanelSvc->SectionHeader && PanelSvc->SectionHeader(PanelSvc->User, EditorOwner, "Selected Agent", true)) {
        const std::string header = selected != 0u
            ? FormatEntityLabel(sceneId, selected)
            : std::string("No entity selected");
        if (PanelSvc->TextColored) {
            PanelSvc->TextColored(PanelSvc->User, EditorOwner,
                selected != 0u ? Kite::SDK::EditorPanelTone::Accent : Kite::SDK::EditorPanelTone::Muted,
                header.c_str());
        }

        if (selected != 0u && RuntimeSvc && RuntimeSvc->GetComponent) {
            const Kite::SDK::EntityRef ref{sceneId, selected};
            void* agentPtr = RuntimeSvc->GetComponent(RuntimeSvc->User, EditorOwner, ref, "kite.ai/AIAgent");
            if (agentPtr) {
                char pathBuf[256]{};
                kite_ai_agent_get_active_path(agentPtr, pathBuf, sizeof(pathBuf));
                const std::string btLine = std::string("BT Path: ") + (pathBuf[0] ? pathBuf : "(idle)");
                if (PanelSvc->Text) PanelSvc->Text(PanelSvc->User, EditorOwner, btLine.c_str());

                std::uint64_t curSpline = 0u;
                std::uint32_t mode = 0u;
                float dist = 0.0f, spd = 1.0f;
                kite_ai_agent_get_patrol_info(agentPtr, &curSpline, &mode, &dist, &spd);
                char patrolLine[192]{};
                const std::string spName = curSpline != 0u ? FormatEntityLabel(sceneId, curSpline) : std::string("(none)");
                std::snprintf(patrolLine, sizeof(patrolLine), "Patrol: %s | %s (%.1fm)",
                              spName.c_str(), PatrolModeLabel(mode), dist);
                if (PanelSvc->Text) PanelSvc->Text(PanelSvc->User, EditorOwner, patrolLine);

                if (PanelSvc->SectionHeader &&
                    PanelSvc->SectionHeader(PanelSvc->User, EditorOwner, "Blackboard", true)) {
                    const std::uint32_t bbCount = kite_ai_agent_get_bb_count(agentPtr);
                    if (bbCount == 0u && PanelSvc->TextColored) {
                        PanelSvc->TextColored(PanelSvc->User, EditorOwner,
                            Kite::SDK::EditorPanelTone::Muted, "(empty)");
                    }
                    for (std::uint32_t i = 0u; i < std::min<std::uint32_t>(bbCount, 32u); ++i) {
                        char name[64]{};
                        std::uint32_t type = 0u;
                        float fv = 0.0f;
                        bool bv = false;
                        std::uint64_t ev = 0u;
                        if (!kite_ai_agent_get_bb_entry(agentPtr, i, name, sizeof(name), &type, &fv, &bv, &ev)) {
                            continue;
                        }
                        char row[192]{};
                        if (type == 0u) {
                            std::snprintf(row, sizeof(row), "%s [%s]: %s", name, BBTypeName(type), bv ? "true" : "false");
                        } else if (type == 4u) {
                            const std::string tgt = ev != 0u ? FormatEntityLabel(sceneId, ev) : std::string("0");
                            std::snprintf(row, sizeof(row), "%s [%s]: %s", name, BBTypeName(type), tgt.c_str());
                        } else {
                            std::snprintf(row, sizeof(row), "%s [%s]: %.2f", name, BBTypeName(type), fv);
                        }
                        if (PanelSvc->Text) PanelSvc->Text(PanelSvc->User, EditorOwner, row);
                    }
                }
            } else if (PanelSvc->TextColored) {
                PanelSvc->TextColored(PanelSvc->User, EditorOwner,
                    Kite::SDK::EditorPanelTone::Muted, "Entity has no kite.ai/AIAgent component");
            }

            void* percPtr = RuntimeSvc->GetComponent(RuntimeSvc->User, EditorOwner, ref, "kite.ai/AIPerception");
            if (percPtr && PanelSvc->SectionHeader &&
                PanelSvc->SectionHeader(PanelSvc->User, EditorOwner, "Perception Threat", true)) {
                float sr = 0.0f, fov = 0.0f, hr = 0.0f, mem = 0.0f, aw = 0.0f, lk[3]{};
                std::uint64_t tgt = 0u;
                kite_ai_perception_get_state(percPtr, &sr, &fov, &hr, &mem, &aw, &tgt, lk);
                float bar = std::clamp(aw, 0.0f, 1.0f);
                if (PanelSvc->SliderFloat) {
                    PanelSvc->SliderFloat(PanelSvc->User, EditorOwner, "Awareness", &bar, 0.0f, 1.0f);
                }
                const std::string tgtLine = "Target: " + FormatEntityLabel(sceneId, tgt);
                if (PanelSvc->Text) PanelSvc->Text(PanelSvc->User, EditorOwner, tgtLine.c_str());
            }
        }
    }

    if (PanelSvc->Separator) PanelSvc->Separator(PanelSvc->User, EditorOwner);
    if (PanelSvc->FindEntitiesWithComponent && PanelSvc->SectionHeader &&
        PanelSvc->SectionHeader(PanelSvc->User, EditorOwner, "Scene AI Agents", false)) {
        std::uint64_t ids[64]{};
        std::uint32_t total = 0u;
        if (PanelSvc->FindEntitiesWithComponent(PanelSvc->User, EditorOwner, sceneId,
                                                "kite.ai/AIAgent", ids, 64u, &total) ==
            Kite::SDK::EditorPanelStatus::Ok) {
            const std::uint32_t n = std::min<std::uint32_t>(total, 64u);
            for (std::uint32_t i = 0u; i < n; ++i) {
                const std::string lbl = FormatEntityLabel(sceneId, ids[i]);
                if (PanelSvc->Button && PanelSvc->Button(PanelSvc->User, EditorOwner, lbl.c_str()) &&
                    PanelSvc->SelectEntity) {
                    PanelSvc->SelectEntity(PanelSvc->User, EditorOwner, sceneId, ids[i]);
                }
            }
        }
    }
}

void DrawAIAgentInspector(void*, Kite::SDK::EntityRef entity, void* value) {
    if (!EditorSvc || !value) return;
    if (EditorSvc->Text) EditorSvc->Text(EditorSvc->User, "AI Agent (Behavior Tree)");
    if (bool* enabled = kite_ai_agent_enabled_ptr(value)) {
        std::uint8_t b = *enabled ? 1u : 0u;
        if (PanelSvc && PanelSvc->Checkbox && PanelSvc->Checkbox(PanelSvc->User, EditorOwner, "Enabled", &b)) {
            *enabled = (b != 0u);
        }
    }
    char pathBuf[256]{};
    kite_ai_agent_get_bt_path(value, pathBuf, sizeof(pathBuf));
    if (PanelSvc && PanelSvc->AssetDropPicker) {
        if (PanelSvc->AssetDropPicker(PanelSvc->User, EditorOwner, "Behavior Tree", pathBuf, sizeof(pathBuf), ".kiteasset")) {
            kite_ai_agent_set_bt_path(value, pathBuf);
        }
    }
    if (float* spd = kite_ai_agent_speed_scale_ptr(value)) {
        if (PanelSvc && PanelSvc->SliderFloat) PanelSvc->SliderFloat(PanelSvc->User, EditorOwner, "Speed Scale", spd, 0.1f, 4.0f);
    }
    std::uint64_t splineId = 0u;
    std::uint32_t mode = 0u;
    float dist = 0.0f, spdScale = 1.0f;
    kite_ai_agent_get_patrol_info(value, &splineId, &mode, &dist, &spdScale);
    static const char* kModes[] = { "Loop", "PingPong", "NetworkRoundRobin", "NetworkRandom", "NetworkClosestHeading" };
    std::int32_t modeIdx = static_cast<std::int32_t>(std::min<std::uint32_t>(mode, 4u));
    if (PanelSvc && PanelSvc->Combo &&
        PanelSvc->Combo(PanelSvc->User, EditorOwner, "Patrol Mode", &modeIdx, kModes, 5u)) {
        kite_ai_agent_set_patrol(value, splineId, static_cast<std::uint32_t>(modeIdx), spdScale);
    }
    if (EditorSvc->Text) {
        const std::string spInfo = "Patrol Spline: " + FormatEntityLabel(entity.Scene, splineId);
        EditorSvc->Text(EditorSvc->User, spInfo.c_str());
    }
}

void DrawAIPerceptionInspector(void*, Kite::SDK::EntityRef, void* value) {
    if (!EditorSvc || !value) return;
    if (EditorSvc->Text) EditorSvc->Text(EditorSvc->User, "AI Perception (Sight / Hearing / Damage)");
    float sr = 22.0f, fov = 100.0f, hr = 1.0f, mem = 6.0f, aw = 0.0f, lk[3]{};
    std::uint64_t tgt = 0u;
    kite_ai_perception_get_state(value, &sr, &fov, &hr, &mem, &aw, &tgt, lk);
    bool changed = false;
    if (PanelSvc && PanelSvc->SliderFloat) {
        changed |= PanelSvc->SliderFloat(PanelSvc->User, EditorOwner, "Sight Range", &sr, 1.0f, 100.0f);
        changed |= PanelSvc->SliderFloat(PanelSvc->User, EditorOwner, "Sight FOV (deg)", &fov, 15.0f, 360.0f);
        changed |= PanelSvc->SliderFloat(PanelSvc->User, EditorOwner, "Hearing Sensitivity", &hr, 0.1f, 5.0f);
        changed |= PanelSvc->SliderFloat(PanelSvc->User, EditorOwner, "Threat Memory (s)", &mem, 0.5f, 30.0f);
    }
    if (changed) kite_ai_perception_set_ranges(value, sr, fov, hr, mem);
}

void DrawAIStimulusInspector(void*, Kite::SDK::EntityRef, void* value) {
    if (!EditorSvc || !value) return;
    if (EditorSvc->Text) EditorSvc->Text(EditorSvc->User, "AI Stimulus Source");
    std::uint32_t team = 0u;
    float vis = 1.0f, noise = 10.0f;
    bool dSight = true, dHear = true;
    kite_ai_stimulus_get_state(value, &team, &vis, &noise, &dSight, &dHear);
    std::int32_t teamI = static_cast<std::int32_t>(team);
    std::uint8_t sB = dSight ? 1u : 0u, hB = dHear ? 1u : 0u;
    bool changed = false;
    if (PanelSvc && PanelSvc->DragInt) {
        changed |= PanelSvc->DragInt(PanelSvc->User, EditorOwner, "Team Id", &teamI, 1.0f, 0, 16);
    }
    if (PanelSvc && PanelSvc->SliderFloat) {
        changed |= PanelSvc->SliderFloat(PanelSvc->User, EditorOwner, "Visibility Scale", &vis, 0.1f, 3.0f);
        changed |= PanelSvc->SliderFloat(PanelSvc->User, EditorOwner, "Default Noise Radius", &noise, 1.0f, 50.0f);
    }
    if (PanelSvc && PanelSvc->Checkbox) {
        changed |= PanelSvc->Checkbox(PanelSvc->User, EditorOwner, "Detectable By Sight", &sB);
        changed |= PanelSvc->Checkbox(PanelSvc->User, EditorOwner, "Detectable By Hearing", &hB);
    }
    if (changed) {
        kite_ai_stimulus_set_state(value, static_cast<std::uint32_t>(std::max(0, teamI)),
                                   vis, noise, sB != 0u, hB != 0u);
    }
}

void DrawAIEQSInspector(void*, Kite::SDK::EntityRef, void* value) {
    if (!EditorSvc || !value) return;
    if (EditorSvc->Text) EditorSvc->Text(EditorSvc->User, "AI Environment Query (EQS-lite)");
    std::uint32_t gen = 2u, cnt = 16u;
    float rad = 12.0f, pref = 8.0f;
    kite_ai_eqs_get_config(value, &gen, &rad, &cnt, &pref);
    static const char* kGens[] = { "Ring", "Grid", "Cover", "Spline" };
    std::int32_t genI = static_cast<std::int32_t>(std::min<std::uint32_t>(gen, 3u));
    std::int32_t cntI = static_cast<std::int32_t>(cnt);
    bool changed = false;
    if (PanelSvc && PanelSvc->Combo) {
        changed |= PanelSvc->Combo(PanelSvc->User, EditorOwner, "Generator", &genI, kGens, 4u);
    }
    if (PanelSvc && PanelSvc->SliderFloat) {
        changed |= PanelSvc->SliderFloat(PanelSvc->User, EditorOwner, "Search Radius", &rad, 2.0f, 60.0f);
        changed |= PanelSvc->SliderFloat(PanelSvc->User, EditorOwner, "Preferred Distance", &pref, 1.0f, 40.0f);
    }
    if (PanelSvc && PanelSvc->DragInt) {
        changed |= PanelSvc->DragInt(PanelSvc->User, EditorOwner, "Sample Count", &cntI, 1.0f, 4, 64);
    }
    if (changed) {
        kite_ai_eqs_set_config(value, static_cast<std::uint32_t>(genI),
                               rad, static_cast<std::uint32_t>(cntI), pref);
    }
}

} // namespace KiteAI::Editor
