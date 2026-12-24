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
#include <limits>
#include <vector>

namespace KiteSpline::Editor {
namespace {

constexpr float kTwoPi = 6.28318530718f;

void AppendCircleRing(std::vector<Kite::SDK::DebugLineDesc>& lines,
                      const float center[3],
                      float radius,
                      std::uint32_t segments,
                      const float rgba[4],
                      bool depthTest) {
    if (radius <= 1e-4f || segments < 4u) return;
    float prev[3]{center[0] + radius, center[1], center[2]};
    for (std::uint32_t i = 1u; i <= segments; ++i) {
        const float ang = (static_cast<float>(i) / static_cast<float>(segments)) * kTwoPi;
        const float cur[3]{center[0] + std::cos(ang) * radius, center[1], center[2] + std::sin(ang) * radius};
        AppendDebugLine(lines, prev, cur, rgba, depthTest);
        std::copy(cur, cur + 3, prev);
    }
}

void AppendCrossMarker(std::vector<Kite::SDK::DebugLineDesc>& lines,
                       const float center[3],
                       float halfSize,
                       const float rgba[4],
                       bool depthTest) {
    const float x0[3]{center[0] - halfSize, center[1], center[2]};
    const float x1[3]{center[0] + halfSize, center[1], center[2]};
    const float z0[3]{center[0], center[1], center[2] - halfSize};
    const float z1[3]{center[0], center[1], center[2] + halfSize};
    const float y0[3]{center[0], center[1] - halfSize * 0.6f, center[2]};
    const float y1[3]{center[0], center[1] + halfSize * 0.6f, center[2]};
    AppendDebugLine(lines, x0, x1, rgba, depthTest);
    AppendDebugLine(lines, z0, z1, rgba, depthTest);
    AppendDebugLine(lines, y0, y1, rgba, depthTest);
}

} // namespace

float DistanceRayToPoint(const float origin[3], const float dir[3], const float pt[3], float& outT) {
    const float ox = pt[0] - origin[0], oy = pt[1] - origin[1], oz = pt[2] - origin[2];
    outT = ox * dir[0] + oy * dir[1] + oz * dir[2];
    if (outT < 0.0f) return 1e20f;
    const float cx = origin[0] + dir[0] * outT - pt[0];
    const float cy = origin[1] + dir[1] * outT - pt[1];
    const float cz = origin[2] + dir[2] * outT - pt[2];
    return std::sqrt(cx * cx + cy * cy + cz * cz);
}

bool RaycastOrGroundPlane(std::uint64_t sceneId,
                          const Kite::SDK::ViewportMouseStatePOD& mouse,
                          float fallbackPlaneY,
                          float outWorld3[3]) {
    if (ViewportToolsSvc && ViewportToolsSvc->RaycastViewport) {
        Kite::SDK::ViewportRayHitPOD hit{};
        if (ViewportToolsSvc->RaycastViewport(
                ViewportToolsSvc->User, EditorOwner, sceneId,
                mouse.RayOrigin, mouse.RayDirection, 5000.0f, &hit) ==
                Kite::SDK::EditorViewportToolStatus::Ok &&
            hit.Hit) {
            outWorld3[0] = hit.Position[0];
            outWorld3[1] = hit.Position[1];
            outWorld3[2] = hit.Position[2];
            return true;
        }
    }
    const float dy = mouse.RayDirection[1];
    if (std::abs(dy) <= 1e-5f) return false;
    const float t = (fallbackPlaneY - mouse.RayOrigin[1]) / dy;
    if (!std::isfinite(t) || t <= 0.0f || t >= 5000.0f) return false;
    outWorld3[0] = mouse.RayOrigin[0] + mouse.RayDirection[0] * t;
    outWorld3[1] = fallbackPlaneY;
    outWorld3[2] = mouse.RayOrigin[2] + mouse.RayDirection[2] * t;
    return true;
}

float ComputeDefaultPlaneY(void* comp, const Kite::SDK::Transform& entityXf) {
    const std::uint32_t count = kite_spline_get_point_count(comp);
    if (count > 0u) {
        float localPt[3]{};
        const std::uint32_t refIdx = std::min(ToolState.SelectedPoint, count - 1u);
        if (kite_spline_get_point(comp, refIdx, localPt, nullptr, nullptr, nullptr, nullptr)) {
            float worldPt[3]{};
            LocalToWorld(entityXf, localPt, worldPt);
            return worldPt[1];
        }
    }
    return entityXf.Position[1];
}

bool PickControlPointHandle(void* comp,
                            const Kite::SDK::Transform& entityXf,
                            const Kite::SDK::ViewportMouseStatePOD& mouse,
                            std::uint32_t& outIdx,
                            float& outWorldY) {
    outIdx = UINT32_MAX;
    float bestErr = 1e20f;
    const std::uint32_t count = kite_spline_get_point_count(comp);
    for (std::uint32_t i = 0u; i < count; ++i) {
        float localPt[3]{};
        if (!kite_spline_get_point(comp, i, localPt, nullptr, nullptr, nullptr, nullptr)) continue;
        float worldPt[3]{};
        LocalToWorld(entityXf, localPt, worldPt);
        float tRay = 0.0f;
        const float dist = DistanceRayToPoint(mouse.RayOrigin, mouse.RayDirection, worldPt, tRay);
        const float pickR = std::clamp(tRay * 0.045f, 0.35f, 2.5f);
        if (dist <= pickR && dist < bestErr) {
            bestErr = dist;
            outIdx = i;
            outWorldY = worldPt[1];
        }
    }
    return outIdx != UINT32_MAX;
}

void AppendDebugLine(std::vector<Kite::SDK::DebugLineDesc>& lines,
                     const float from[3],
                     const float to[3],
                     const float rgba[4],
                     bool depthTest) {
    Kite::SDK::DebugLineDesc l{};
    l.From[0] = from[0]; l.From[1] = from[1]; l.From[2] = from[2];
    l.To[0] = to[0]; l.To[1] = to[1]; l.To[2] = to[2];
    l.Color[0] = rgba[0]; l.Color[1] = rgba[1]; l.Color[2] = rgba[2]; l.Color[3] = rgba[3];
    l.DepthTest = depthTest ? 1u : 0u;
    lines.push_back(l);
}

void UpdateSplineHoverState(std::uint64_t sceneId,
                            void* comp,
                            const Kite::SDK::Transform& entityXf,
                            const Kite::SDK::ViewportMouseStatePOD* mouse) {
    ToolState.Hover = {};
    if (!comp || !mouse) return;

    const std::uint32_t count = kite_spline_get_point_count(comp);
    const std::uint32_t mode = kite_spline_get_mode(comp);

    // 1. Tangent handle hover takes priority on selected knot for Bezier/Hermite
    if ((mode == 2u || mode == 3u) && ToolState.SelectedPoint < count) {
        float localPt[3]{}, tin[3]{}, tout[3]{};
        if (kite_spline_get_point(comp, ToolState.SelectedPoint, localPt, tin, tout, nullptr, nullptr)) {
            const float lIn[3]{localPt[0] + tin[0], localPt[1] + tin[1], localPt[2] + tin[2]};
            const float lOut[3]{localPt[0] + tout[0], localPt[1] + tout[1], localPt[2] + tout[2]};
            float wIn[3]{}, wOut[3]{};
            LocalToWorld(entityXf, lIn, wIn);
            LocalToWorld(entityXf, lOut, wOut);
            float tIn = 0.0f, tOut = 0.0f;
            const float dIn = DistanceRayToPoint(mouse->RayOrigin, mouse->RayDirection, wIn, tIn);
            const float dOut = DistanceRayToPoint(mouse->RayOrigin, mouse->RayDirection, wOut, tOut);
            const float rIn = std::clamp(tIn * 0.04f, 0.25f, 2.0f);
            const float rOut = std::clamp(tOut * 0.04f, 0.25f, 2.0f);
            if (dIn <= rIn || dOut <= rOut) {
                const bool chooseOut = (dOut <= rOut) && (dIn > rIn || dOut <= dIn);
                ToolState.Hover.PointIndex = ToolState.SelectedPoint;
                ToolState.Hover.Handle = chooseOut ? DragHandleKind::TangentOut : DragHandleKind::TangentIn;
                std::copy(chooseOut ? wOut : wIn, (chooseOut ? wOut : wIn) + 3, ToolState.Hover.WorldPos);
                return;
            }
        }
    }

    // 2. Control point hover
    std::uint32_t hitIdx = UINT32_MAX;
    float hitY = 0.0f;
    if (PickControlPointHandle(comp, entityXf, *mouse, hitIdx, hitY)) {
        float localPt[3]{};
        if (kite_spline_get_point(comp, hitIdx, localPt, nullptr, nullptr, nullptr, nullptr)) {
            ToolState.Hover.PointIndex = hitIdx;
            ToolState.Hover.Handle = DragHandleKind::Point;
            LocalToWorld(entityXf, localPt, ToolState.Hover.WorldPos);
        }
    }

    // 3. Surface/ground snap preview ray when Shift is held or actively dragging a point
    if (mouse->ShiftHeld != 0u || ToolState.ActiveDrag == DragHandleKind::Point) {
        const float fallbackY = (ToolState.ActiveDrag == DragHandleKind::Point)
            ? ToolState.DragPlaneY
            : ComputeDefaultPlaneY(comp, entityXf);
        float snapW[3]{};
        if (RaycastOrGroundPlane(sceneId, *mouse, fallbackY, snapW)) {
            if (ToolState.SnapMode == SurfaceSnapMode::Terrain) {
                SnapPointToTerrainWorld(sceneId, snapW);
            }
            ToolState.Hover.HasSnapPreview = true;
            std::copy(snapW, snapW + 3, ToolState.Hover.SnapWorldPos);
        }
    }
}

void DrawHoverAndSnapPreviewOverlay(std::uint64_t sceneId,
                                    void* comp,
                                    const Kite::SDK::Transform& entityXf,
                                    const Kite::SDK::ViewportMouseStatePOD* mouse,
                                    std::vector<Kite::SDK::DebugLineDesc>& overlayLines) {
    UpdateSplineHoverState(sceneId, comp, entityXf, mouse);

    static constexpr float kHoverRingCol[4]{0.95f, 0.98f, 1.0f, 0.95f};
    static constexpr float kSnapRayCol[4]{0.85f, 0.60f, 0.24f, 0.9f};
    static constexpr float kSnapRingCol[4]{0.98f, 0.72f, 0.22f, 1.0f};

    if (ToolState.Hover.PointIndex != UINT32_MAX && ToolState.Hover.Handle != DragHandleKind::None) {
        const float ringRadius = (ToolState.Hover.Handle == DragHandleKind::Point) ? 0.65f : 0.38f;
        AppendCircleRing(overlayLines, ToolState.Hover.WorldPos, ringRadius, 20u, kHoverRingCol, false);
    }

    if (ToolState.Hover.HasSnapPreview) {
        const float* p = ToolState.Hover.SnapWorldPos;
        AppendCircleRing(overlayLines, p, 0.55f, 20u, kSnapRingCol, false);
        AppendCrossMarker(overlayLines, p, 0.45f, kSnapRingCol, false);
        const float rayTop[3]{p[0], p[1] + 2.5f, p[2]};
        AppendDebugLine(overlayLines, rayTop, p, kSnapRayCol, true);
    }
}

} // namespace KiteSpline::Editor
