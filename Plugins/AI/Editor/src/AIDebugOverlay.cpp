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
#include <cmath>
#include <vector>

namespace KiteAI::Editor {
namespace {

constexpr float kDegToRad = 0.01745329252f;
constexpr float kTwoPi = 6.28318530718f;

void AddLine(std::vector<Kite::SDK::DebugLineDesc>& lines,
             const float a[3], const float b[3], const float c[4]) {
    Kite::SDK::DebugLineDesc l{};
    l.From[0] = a[0]; l.From[1] = a[1]; l.From[2] = a[2];
    l.To[0] = b[0]; l.To[1] = b[1]; l.To[2] = b[2];
    l.Color[0] = c[0]; l.Color[1] = c[1]; l.Color[2] = c[2]; l.Color[3] = c[3];
    l.DepthTest = 0u;
    lines.push_back(l);
}

void AddCircle(std::vector<Kite::SDK::DebugLineDesc>& lines,
               const float center[3], float radius, const float color[4], int segs = 24) {
    for (int i = 0; i < segs; ++i) {
        const float a0 = (static_cast<float>(i) / segs) * kTwoPi;
        const float a1 = (static_cast<float>(i + 1) / segs) * kTwoPi;
        const float p0[3]{center[0] + std::cos(a0) * radius, center[1] + 0.1f, center[2] + std::sin(a0) * radius};
        const float p1[3]{center[0] + std::cos(a1) * radius, center[1] + 0.1f, center[2] + std::sin(a1) * radius};
        AddLine(lines, p0, p1, color);
    }
}

void ForwardFromQuatWxyz(const float q[4], float outFwd[3]) {
    const float qw = q[0], qx = q[1], qy = q[2], qz = q[3];
    outFwd[0] = -2.0f * (qx * qz + qw * qy);
    outFwd[1] = 0.0f;
    outFwd[2] = -(1.0f - 2.0f * (qx * qx + qy * qy));
    const float len = std::sqrt(outFwd[0] * outFwd[0] + outFwd[2] * outFwd[2]);
    if (len > 1e-4f) { outFwd[0] /= len; outFwd[2] /= len; }
    else { outFwd[0] = 0.0f; outFwd[2] = -1.0f; }
}

} // namespace

bool AIOverlayIsActive(void*, std::uint64_t, std::uint64_t) {
    return OverlayFlags.AnyEnabled();
}

bool AIOverlayWantsCapture(void*, std::uint64_t, const Kite::SDK::ViewportMouseStatePOD*) {
    return false; // Passive debug overlays never steal viewport input
}

bool AIOverlayOnEvent(void*, std::uint64_t, std::uint64_t, const Kite::SDK::ViewportMouseStatePOD*) {
    return false;
}

void AIOverlayOnDraw(void*, std::uint64_t sceneId, std::uint64_t selectedEntityUUID,
                     const Kite::SDK::ViewportMouseStatePOD*) {
    if (!OverlayFlags.AnyEnabled() || !ViewportToolsSvc || !ViewportToolsSvc->DrawOverlayLines ||
        !RuntimeSvc || !RuntimeSvc->GetComponent || !RuntimeSvc->GetTransform || sceneId == 0u) {
        return;
    }

    std::vector<std::uint64_t> entities;
    if (selectedEntityUUID != 0u) {
        entities.push_back(selectedEntityUUID);
    } else if (PanelSvc && PanelSvc->FindEntitiesWithComponent) {
        std::uint64_t buf[64]{};
        std::uint32_t total = 0u;
        if (PanelSvc->FindEntitiesWithComponent(PanelSvc->User, EditorOwner, sceneId,
                                                "kite.ai/AIAgent", buf, 64u, &total) ==
            Kite::SDK::EditorPanelStatus::Ok) {
            entities.assign(buf, buf + std::min<std::uint32_t>(total, 64u));
        }
    }

    std::vector<Kite::SDK::DebugLineDesc> lines;
    for (std::uint64_t eid : entities) {
        const Kite::SDK::EntityRef ref{sceneId, eid};
        Kite::SDK::Transform xf{};
        if (!RuntimeSvc->GetTransform(RuntimeSvc->User, EditorOwner, ref, &xf)) continue;

        if (OverlayFlags.ShowSightCones || OverlayFlags.ShowHearingRings) {
            if (void* perc = RuntimeSvc->GetComponent(RuntimeSvc->User, EditorOwner, ref, "kite.ai/AIPerception")) {
                float sr = 0.0f, fov = 0.0f, hr = 0.0f, mem = 0.0f, aw = 0.0f, lk[3]{};
                std::uint64_t tgt = 0u;
                kite_ai_perception_get_state(perc, &sr, &fov, &hr, &mem, &aw, &tgt, lk);
                if (OverlayFlags.ShowSightCones) {
                    const float color[4]{
                        aw > 0.25f ? 0.96f : 0.25f,
                        aw > 0.25f ? 0.62f : 0.78f,
                        aw > 0.25f ? 0.14f : 0.85f,
                        0.85f
                    };
                    float fwd[3]{};
                    ForwardFromQuatWxyz(xf.Rotation, fwd);
                    const float baseAng = std::atan2(fwd[2], fwd[0]);
                    const float half = std::clamp(fov * 0.5f, 5.0f, 179.0f) * kDegToRad;
                    const float apex[3]{xf.Position[0], xf.Position[1] + 1.4f, xf.Position[2]};
                    const float lPt[3]{apex[0] + std::cos(baseAng - half) * sr, apex[1], apex[2] + std::sin(baseAng - half) * sr};
                    const float rPt[3]{apex[0] + std::cos(baseAng + half) * sr, apex[1], apex[2] + std::sin(baseAng + half) * sr};
                    AddLine(lines, apex, lPt, color);
                    AddLine(lines, apex, rPt, color);
                    constexpr int kArcSegs = 12;
                    for (int s = 0; s < kArcSegs; ++s) {
                        const float a0 = baseAng - half + (2.0f * half) * (static_cast<float>(s) / kArcSegs);
                        const float a1 = baseAng - half + (2.0f * half) * (static_cast<float>(s + 1) / kArcSegs);
                        const float p0[3]{apex[0] + std::cos(a0) * sr, apex[1], apex[2] + std::sin(a0) * sr};
                        const float p1[3]{apex[0] + std::cos(a1) * sr, apex[1], apex[2] + std::sin(a1) * sr};
                        AddLine(lines, p0, p1, color);
                    }
                }
                if (OverlayFlags.ShowHearingRings) {
                    const float hearColor[4]{0.42f, 0.72f, 0.98f, 0.65f};
                    AddCircle(lines, xf.Position, std::max(1.0f, 10.0f * hr), hearColor, 24);
                }
            }
        }

        if (OverlayFlags.ShowPatrolPath) {
            if (void* agent = RuntimeSvc->GetComponent(RuntimeSvc->User, EditorOwner, ref, "kite.ai/AIAgent")) {
                float goal[3]{};
                if (kite_ai_agent_get_move_goal(agent, goal)) {
                    const float pathColor[4]{0.95f, 0.75f, 0.2f, 0.9f};
                    const float from[3]{xf.Position[0], xf.Position[1] + 0.3f, xf.Position[2]};
                    const float to[3]{goal[0], goal[1] + 0.3f, goal[2]};
                    AddLine(lines, from, to, pathColor);
                    if (ViewportToolsSvc->DrawGizmoHandle) {
                        ViewportToolsSvc->DrawGizmoHandle(ViewportToolsSvc->User, EditorOwner, sceneId,
                                                          to, 0.3f, pathColor, 0u);
                    }
                }
            }
        }

        if (OverlayFlags.ShowEQSCandidates && ViewportToolsSvc->DrawGizmoHandle) {
            if (void* eqs = RuntimeSvc->GetComponent(RuntimeSvc->User, EditorOwner, ref, "kite.ai/AIEnvironmentQuery")) {
                float posBuf[64 * 3]{};
                float scoreBuf[64]{};
                const std::uint32_t n = kite_ai_eqs_get_candidates(eqs, posBuf, scoreBuf, 64u);
                for (std::uint32_t i = 0u; i < n; ++i) {
                    const float sc = std::clamp(scoreBuf[i], 0.0f, 1.0f);
                    const float dotColor[4]{1.0f - sc, sc, 0.2f, 0.95f};
                    ViewportToolsSvc->DrawGizmoHandle(ViewportToolsSvc->User, EditorOwner, sceneId,
                                                      posBuf + i * 3u, 0.18f + sc * 0.12f, dotColor, 0u);
                }
            }
        }
    }

    if (!lines.empty()) {
        ViewportToolsSvc->DrawOverlayLines(ViewportToolsSvc->User, EditorOwner, sceneId,
                                           lines.data(), static_cast<std::uint32_t>(lines.size()));
    }
}

} // namespace KiteAI::Editor
