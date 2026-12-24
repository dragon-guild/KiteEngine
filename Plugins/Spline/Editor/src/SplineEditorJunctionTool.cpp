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

#include "SplineEditorInternal.hpp"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace KiteSpline::Editor {
namespace {

constexpr float kTwoPi = 6.28318530718f;
constexpr float kDegToRad = 0.01745329252f;
constexpr float kRadToDeg = 57.2957795131f;

enum class JunctionHandleKind : std::uint8_t {
    None = 0,
    Fillet = 1,
    InnerIsland = 2,
    DefaultWidth = 3,
    DetachedArmAngle = 4
};

struct JunctionToolState {
    JunctionHandleKind ActiveHandle = JunctionHandleKind::None;
    std::uint32_t ActiveArmIndex = 0u;
    float DragPlaneY = 0.0f;
    std::string DragStartSnapshot;
};

JunctionToolState g_JState{};

void AppendRingXZ(std::vector<Kite::SDK::DebugLineDesc>& lines,
                  const float center[3],
                  float radius,
                  const float rgba[4],
                  bool depthTest) {
    if (radius <= 0.05f) return;
    constexpr std::uint32_t kSegs = 32u;
    float prev[3]{center[0] + radius, center[1] + 0.08f, center[2]};
    for (std::uint32_t i = 1u; i <= kSegs; ++i) {
        const float a = (static_cast<float>(i) / static_cast<float>(kSegs)) * kTwoPi;
        const float cur[3]{center[0] + std::cos(a) * radius, center[1] + 0.08f, center[2] + std::sin(a) * radius};
        AppendDebugLine(lines, prev, cur, rgba, depthTest);
        std::copy(cur, cur + 3, prev);
    }
}

bool RayPlaneY(const Kite::SDK::ViewportMouseStatePOD& mouse, float planeY, float outW[3]) {
    const float dy = mouse.RayDirection[1];
    if (std::abs(dy) <= 1e-5f) return false;
    const float t = (planeY - mouse.RayOrigin[1]) / dy;
    if (!std::isfinite(t) || t <= 0.0f || t >= 5000.0f) return false;
    outW[0] = mouse.RayOrigin[0] + mouse.RayDirection[0] * t;
    outW[1] = planeY;
    outW[2] = mouse.RayOrigin[2] + mouse.RayDirection[2] * t;
    return true;
}

} // namespace

bool IsJunctionToolActive(std::uint64_t sceneId, std::uint64_t selectedEntityUUID) {
    return FindSelectedJunctionComponent(sceneId, selectedEntityUUID) != nullptr;
}

bool JunctionToolWantsCapture(std::uint64_t, const Kite::SDK::ViewportMouseStatePOD*) {
    return g_JState.ActiveHandle != JunctionHandleKind::None;
}

bool JunctionToolOnViewportEvent(std::uint64_t sceneId,
                                 std::uint64_t selectedEntityUUID,
                                 const Kite::SDK::ViewportMouseStatePOD* mouse) {
    if (!mouse) return false;
    void* jComp = FindSelectedJunctionComponent(sceneId, selectedEntityUUID);
    if (!jComp) {
        g_JState = {};
        return false;
    }

    Kite::SDK::Transform xf{};
    GetEntityWorldTransform(sceneId, selectedEntityUUID, xf);
    const float* c = xf.Position;
    const std::uint8_t topo = kite_junction_get_topology(jComp);
    float* filletPtr = kite_junction_fillet_ptr(jComp);
    float* islandPtr = kite_junction_island_ptr(jComp);
    float* widthPtr = kite_junction_default_width_ptr(jComp);
    const float fillet = filletPtr ? std::max(0.5f, *filletPtr) : 3.0f;
    const float island = islandPtr ? std::max(0.5f, *islandPtr) : 4.0f;
    const float defWidth = widthPtr ? std::max(1.0f, *widthPtr) : 8.0f;
    const float outerR = (topo == 3u) ? (island + defWidth) : (defWidth * 0.5f + fillet);

    if (mouse->LeftPressed != 0u && g_JState.ActiveHandle == JunctionHandleKind::None) {
        const float filletPos[3]{c[0] + outerR, c[1] + 0.15f, c[2]};
        const float widthPos[3]{c[0] - defWidth * 0.5f, c[1] + 0.15f, c[2]};
        const float islandPos[3]{c[0], c[1] + 0.15f, c[2] + island};

        auto hit = [&](const float p[3]) -> bool {
            float tRay = 0.0f;
            const float d = DistanceRayToPoint(mouse->RayOrigin, mouse->RayDirection, p, tRay);
            return d <= std::clamp(tRay * 0.05f, 0.35f, 2.5f);
        };

        if (topo == 3u && hit(islandPos)) {
            g_JState = {JunctionHandleKind::InnerIsland, 0u, c[1], CaptureJunctionSnapshot(jComp)};
            return true;
        }
        if (hit(filletPos)) {
            g_JState = {JunctionHandleKind::Fillet, 0u, c[1], CaptureJunctionSnapshot(jComp)};
            return true;
        }
        if (hit(widthPos)) {
            g_JState = {JunctionHandleKind::DefaultWidth, 0u, c[1], CaptureJunctionSnapshot(jComp)};
            return true;
        }

        const std::uint32_t armCount = kite_junction_get_arm_count(jComp);
        for (std::uint32_t i = 0u; i < armCount; ++i) {
            std::uint64_t uuid = 0u;
            std::uint8_t attachEnd = 1u, crosswalk = 1u;
            float w = 8.0f, ang = 0.0f, roll = 0.0f;
            if (kite_junction_get_arm(jComp, i, &uuid, &attachEnd, &w, &ang, &roll, &crosswalk) && uuid == 0u) {
                const float rad = ang * kDegToRad;
                const float armPos[3]{c[0] + std::cos(rad) * (outerR + 2.5f), c[1] + 0.15f, c[2] + std::sin(rad) * (outerR + 2.5f)};
                if (hit(armPos)) {
                    g_JState = {JunctionHandleKind::DetachedArmAngle, i, c[1], CaptureJunctionSnapshot(jComp)};
                    return true;
                }
            }
        }
    }

    if (g_JState.ActiveHandle != JunctionHandleKind::None && mouse->LeftDown != 0u) {
        float wPt[3]{};
        if (RayPlaneY(*mouse, g_JState.DragPlaneY, wPt)) {
            const float dx = wPt[0] - c[0];
            const float dz = wPt[2] - c[2];
            const float distXZ = std::sqrt(dx * dx + dz * dz);
            if (g_JState.ActiveHandle == JunctionHandleKind::Fillet && filletPtr) {
                *filletPtr = std::clamp(distXZ - defWidth * 0.5f, 0.5f, 40.0f);
                kite_junction_rebuild_now(jComp);
            } else if (g_JState.ActiveHandle == JunctionHandleKind::InnerIsland && islandPtr) {
                *islandPtr = std::clamp(distXZ, 1.0f, 50.0f);
                kite_junction_rebuild_now(jComp);
            } else if (g_JState.ActiveHandle == JunctionHandleKind::DefaultWidth && widthPtr) {
                *widthPtr = std::clamp(distXZ * 2.0f, 2.0f, 40.0f);
                kite_junction_rebuild_now(jComp);
            } else if (g_JState.ActiveHandle == JunctionHandleKind::DetachedArmAngle) {
                std::uint64_t uuid = 0u;
                std::uint8_t attachEnd = 1u, crosswalk = 1u;
                float w = 8.0f, ang = 0.0f, roll = 0.0f;
                if (kite_junction_get_arm(jComp, g_JState.ActiveArmIndex, &uuid, &attachEnd, &w, &ang, &roll, &crosswalk)) {
                    ang = std::atan2(dz, dx) * kRadToDeg;
                    (void)kite_junction_set_arm(jComp, g_JState.ActiveArmIndex, uuid, attachEnd, w, ang, roll, crosswalk);
                    kite_junction_rebuild_now(jComp);
                }
            }
        }
        return true;
    }

    if (g_JState.ActiveHandle != JunctionHandleKind::None && mouse->LeftReleased != 0u) {
        std::string after = CaptureJunctionSnapshot(jComp);
        PushJunctionUndoSnapshot(sceneId, selectedEntityUUID, "Edit Junction",
                                 std::move(g_JState.DragStartSnapshot), std::move(after));
        g_JState = {};
        return true;
    }

    return false;
}

void JunctionToolOnDrawOverlay(std::uint64_t sceneId,
                               std::uint64_t selectedEntityUUID,
                               const Kite::SDK::ViewportMouseStatePOD*) {
    if (!ViewportToolsSvc) return;
    void* jComp = FindSelectedJunctionComponent(sceneId, selectedEntityUUID);
    if (!jComp) return;

    Kite::SDK::Transform xf{};
    GetEntityWorldTransform(sceneId, selectedEntityUUID, xf);
    const float* c = xf.Position;
    const std::uint8_t topo = kite_junction_get_topology(jComp);
    const float fillet = kite_junction_fillet_ptr(jComp) ? std::max(0.5f, *kite_junction_fillet_ptr(jComp)) : 3.0f;
    const float island = kite_junction_island_ptr(jComp) ? std::max(0.5f, *kite_junction_island_ptr(jComp)) : 4.0f;
    const float defWidth = kite_junction_default_width_ptr(jComp) ? std::max(1.0f, *kite_junction_default_width_ptr(jComp)) : 8.0f;
    const float outerR = (topo == 3u) ? (island + defWidth) : (defWidth * 0.5f + fillet);

    static constexpr float kOuterCol[4]{0.98f, 0.72f, 0.22f, 1.0f};
    static constexpr float kIslandCol[4]{0.20f, 0.90f, 0.98f, 1.0f};
    static constexpr float kWidthCol[4]{0.25f, 0.95f, 0.60f, 1.0f};
    static constexpr float kArmCol[4]{0.85f, 0.88f, 0.95f, 0.85f};

    std::vector<Kite::SDK::DebugLineDesc> lines;
    AppendRingXZ(lines, c, outerR, kOuterCol, false);
    if (topo == 3u) AppendRingXZ(lines, c, island, kIslandCol, false);

    const float filletPos[3]{c[0] + outerR, c[1] + 0.15f, c[2]};
    const float widthPos[3]{c[0] - defWidth * 0.5f, c[1] + 0.15f, c[2]};
    const float islandPos[3]{c[0], c[1] + 0.15f, c[2] + island};
    AppendDebugLine(lines, c, widthPos, kWidthCol, false);

    const std::uint32_t armCount = kite_junction_get_arm_count(jComp);
    for (std::uint32_t i = 0u; i < armCount; ++i) {
        std::uint64_t uuid = 0u;
        std::uint8_t attachEnd = 1u, crosswalk = 1u;
        float w = 8.0f, ang = 0.0f, roll = 0.0f;
        if (kite_junction_get_arm(jComp, i, &uuid, &attachEnd, &w, &ang, &roll, &crosswalk)) {
            const float rad = ang * kDegToRad;
            const float armPos[3]{c[0] + std::cos(rad) * (outerR + 2.5f), c[1] + 0.15f, c[2] + std::sin(rad) * (outerR + 2.5f)};
            AppendDebugLine(lines, c, armPos, kArmCol, false);
            if (uuid == 0u && ViewportToolsSvc->DrawGizmoHandle) {
                ViewportToolsSvc->DrawGizmoHandle(ViewportToolsSvc->User, EditorOwner, sceneId, armPos, 0.30f, kArmCol, 2u);
            }
        }
    }

    if (ViewportToolsSvc->DrawGizmoHandle) {
        ViewportToolsSvc->DrawGizmoHandle(ViewportToolsSvc->User, EditorOwner, sceneId, filletPos, 0.36f, kOuterCol, 1u);
        ViewportToolsSvc->DrawGizmoHandle(ViewportToolsSvc->User, EditorOwner, sceneId, widthPos, 0.32f, kWidthCol, 1u);
        if (topo == 3u) {
            ViewportToolsSvc->DrawGizmoHandle(ViewportToolsSvc->User, EditorOwner, sceneId, islandPos, 0.34f, kIslandCol, 2u);
        }
    }

    if (!lines.empty() && HasViewportToolDrawOverlayLines()) {
        ViewportToolsSvc->DrawOverlayLines(ViewportToolsSvc->User, EditorOwner, sceneId,
                                           lines.data(), static_cast<std::uint32_t>(lines.size()));
    }
}

void JunctionToolOnDeactivated(const Kite::SDK::EditorPanelContextPOD*) {
    g_JState = {};
}

} // namespace KiteSpline::Editor
