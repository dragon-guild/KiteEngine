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
#include <array>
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

    if (ToolState.ActiveMagneticSnap.Kind != MagneticSnapKind::None) {
        AppendMagneticSnapOverlay(ToolState.ActiveMagneticSnap, overlayLines);
    }
}

namespace {

float Distance3(const float a[3], const float b[3]) {
    const float dx = a[0] - b[0];
    const float dy = a[1] - b[1];
    const float dz = a[2] - b[2];
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

void Normalize3(float v[3]) {
    const float len = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (len > 1e-5f) {
        v[0] /= len; v[1] /= len; v[2] /= len;
    } else {
        v[0] = 0.0f; v[1] = 0.0f; v[2] = 1.0f;
    }
}

void ComputeEndpointWorldTangent(void* comp,
                                 const Kite::SDK::Transform& xf,
                                 std::uint32_t endIdx,
                                 std::uint32_t count,
                                 float outDir3[3]) {
    outDir3[0] = 0.0f; outDir3[1] = 0.0f; outDir3[2] = 1.0f;
    if (count < 2u) return;
    float pA[3]{}, pB[3]{};
    const std::uint32_t neighbor = (endIdx == 0u) ? 1u : (endIdx - 1u);
    if (!kite_spline_get_point(comp, endIdx, pA, nullptr, nullptr, nullptr, nullptr) ||
        !kite_spline_get_point(comp, neighbor, pB, nullptr, nullptr, nullptr, nullptr)) {
        return;
    }
    float wA[3]{}, wB[3]{};
    LocalToWorld(xf, pA, wA);
    LocalToWorld(xf, pB, wB);
    outDir3[0] = wA[0] - wB[0];
    outDir3[1] = wA[1] - wB[1];
    outDir3[2] = wA[2] - wB[2];
    Normalize3(outDir3);
}

void UpsertJunctionArm(void* junctionComp,
                       std::uint64_t splineUuid,
                       std::uint8_t attachEnd,
                       float width) {
    if (!junctionComp || splineUuid == 0u) return;
    const std::uint32_t armCount = kite_junction_get_arm_count(junctionComp);
    for (std::uint32_t i = 0u; i < armCount; ++i) {
        std::uint64_t existingUuid = 0u;
        std::uint8_t existingEnd = 0u, crosswalk = 1u;
        float w = 8.0f, ang = 0.0f, roll = 0.0f;
        if (kite_junction_get_arm(junctionComp, i, &existingUuid, &existingEnd, &w, &ang, &roll, &crosswalk) &&
            existingUuid == splineUuid && existingEnd == attachEnd) {
            (void)kite_junction_set_arm(junctionComp, i, splineUuid, attachEnd, width, ang, roll, crosswalk);
            return;
        }
    }
    (void)kite_junction_add_arm(junctionComp, splineUuid, attachEnd, width, static_cast<float>(armCount) * 90.0f, 0.0f);
}

void AppendDashedLine(std::vector<Kite::SDK::DebugLineDesc>& lines,
                      const float from[3],
                      const float to[3],
                      std::uint32_t dashes,
                      const float rgba[4],
                      bool depthTest) {
    if (dashes == 0u) return;
    const float inv = 1.0f / static_cast<float>(dashes * 2u);
    for (std::uint32_t i = 0u; i < dashes; ++i) {
        const float t0 = static_cast<float>(i * 2u) * inv;
        const float t1 = static_cast<float>(i * 2u + 1u) * inv;
        const float a[3]{from[0] + (to[0] - from[0]) * t0,
                         from[1] + (to[1] - from[1]) * t0,
                         from[2] + (to[2] - from[2]) * t0};
        const float b[3]{from[0] + (to[0] - from[0]) * t1,
                         from[1] + (to[1] - from[1]) * t1,
                         from[2] + (to[2] - from[2]) * t1};
        AppendDebugLine(lines, a, b, rgba, depthTest);
    }
}

} // namespace

bool EvaluateMagneticSnap(std::uint64_t sceneId,
                          std::uint64_t selfSplineEntityId,
                          std::uint32_t draggedKnotIdx,
                          std::uint32_t pointCount,
                          const float worldPos3[3],
                          MagneticSnapCandidate& outCandidate) {
    outCandidate = {};
    if (!ToolState.MagneticSnapEnabled || !worldPos3 || !PanelSvc || !PanelSvc->FindEntitiesWithComponent ||
        !RuntimeSvc || !RuntimeSvc->GetComponent || EditorOwner == 0u || sceneId == 0u) {
        return false;
    }
    const bool isEndpoint = (draggedKnotIdx == 0u) || (draggedKnotIdx + 1u >= pointCount);
    if (!isEndpoint) return false;

    const float radius = std::max(0.25f, ToolState.MagneticSnapRadius);
    float bestScore = radius + 1e-4f;

    // 1. Check existing Junction entities (preferred slightly on near-ties)
    std::array<std::uint64_t, 64> junctions{};
    std::uint32_t jTotal = 0u;
    if (PanelSvc->FindEntitiesWithComponent(
            PanelSvc->User, EditorOwner, sceneId, "kite.spline/Junction",
            junctions.data(), static_cast<std::uint32_t>(junctions.size()), &jTotal) ==
        Kite::SDK::EditorPanelStatus::Ok) {
        const std::uint32_t jCount = std::min<std::uint32_t>(jTotal, static_cast<std::uint32_t>(junctions.size()));
        for (std::uint32_t i = 0u; i < jCount; ++i) {
            Kite::SDK::Transform jXf{};
            GetEntityWorldTransform(sceneId, junctions[i], jXf);
            const float dist = Distance3(worldPos3, jXf.Position);
            const float score = dist - 0.15f; // favor existing junctions on near-ties
            if (dist <= radius && score < bestScore) {
                bestScore = score;
                outCandidate.Kind = MagneticSnapKind::Junction;
                outCandidate.TargetEntityUUID = junctions[i];
                outCandidate.TargetAttachEnd = 0u;
                outCandidate.Distance = dist;
                std::copy(jXf.Position, jXf.Position + 3, outCandidate.SnappedWorldPos);
                outCandidate.TargetTangentDir[0] = 0.0f;
                outCandidate.TargetTangentDir[1] = 0.0f;
                outCandidate.TargetTangentDir[2] = 1.0f;
            }
        }
    }

    // 2. Check free endpoints of other Spline entities
    std::array<std::uint64_t, 64> splines{};
    std::uint32_t sTotal = 0u;
    if (PanelSvc->FindEntitiesWithComponent(
            PanelSvc->User, EditorOwner, sceneId, "kite.spline/Spline",
            splines.data(), static_cast<std::uint32_t>(splines.size()), &sTotal) ==
        Kite::SDK::EditorPanelStatus::Ok) {
        const std::uint32_t sCount = std::min<std::uint32_t>(sTotal, static_cast<std::uint32_t>(splines.size()));
        for (std::uint32_t i = 0u; i < sCount; ++i) {
            const std::uint64_t otherId = splines[i];
            if (otherId == selfSplineEntityId) continue;
            void* otherComp = RuntimeSvc->GetComponent(
                RuntimeSvc->User, EditorOwner, {sceneId, otherId}, "kite.spline/Spline");
            if (!otherComp || kite_spline_get_closed(otherComp)) continue;
            const std::uint32_t otherCount = kite_spline_get_point_count(otherComp);
            if (otherCount < 2u) continue;
            Kite::SDK::Transform otherXf{};
            GetEntityWorldTransform(sceneId, otherId, otherXf);
            const std::uint32_t ends[2]{0u, otherCount - 1u};
            for (std::uint8_t e = 0u; e < 2u; ++e) {
                float localPt[3]{}, worldPt[3]{};
                if (!kite_spline_get_point(otherComp, ends[e], localPt, nullptr, nullptr, nullptr, nullptr)) continue;
                LocalToWorld(otherXf, localPt, worldPt);
                const float dist = Distance3(worldPos3, worldPt);
                if (dist <= radius && dist < bestScore) {
                    bestScore = dist;
                    outCandidate.Kind = MagneticSnapKind::SplineEndpoint;
                    outCandidate.TargetEntityUUID = otherId;
                    outCandidate.TargetAttachEnd = e;
                    outCandidate.Distance = dist;
                    std::copy(worldPt, worldPt + 3, outCandidate.SnappedWorldPos);
                    ComputeEndpointWorldTangent(otherComp, otherXf, ends[e], otherCount, outCandidate.TargetTangentDir);
                }
            }
        }
    }

    return outCandidate.Kind != MagneticSnapKind::None;
}

bool CommitMagneticSnapBinding(std::uint64_t sceneId,
                               std::uint64_t selfSplineEntityId,
                               void* selfSplineComp,
                               std::uint32_t attachEnd,
                               const MagneticSnapCandidate& candidate) {
    if (candidate.Kind == MagneticSnapKind::None || !selfSplineComp || !RuntimeSvc || !RuntimeSvc->GetComponent ||
        EditorOwner == 0u || sceneId == 0u || selfSplineEntityId == 0u) {
        return false;
    }

    float selfWidth = 8.0f;
    if (float* wPtr = kite_spline_width(selfSplineComp)) {
        selfWidth = std::max(0.5f, *wPtr);
    }

    if (candidate.Kind == MagneticSnapKind::Junction) {
        void* jComp = RuntimeSvc->GetComponent(
            RuntimeSvc->User, EditorOwner, {sceneId, candidate.TargetEntityUUID}, "kite.spline/Junction");
        if (!jComp) return false;
        UpsertJunctionArm(jComp, selfSplineEntityId, static_cast<std::uint8_t>(attachEnd ? 1u : 0u), selfWidth);
        (void)kite_junction_snap_connected_arms(jComp);
        kite_junction_rebuild_now(jComp);
        return true;
    }

    if (candidate.Kind == MagneticSnapKind::SplineEndpoint && ToolState.AutoCreateJunctionOnSnap &&
        PanelSvc && PanelSvc->CreateEntityWithComponent) {
        std::uint64_t newJunctionId = 0u;
        if (PanelSvc->CreateEntityWithComponent(
                PanelSvc->User, EditorOwner, sceneId, "Junction", "kite.spline/Junction", &newJunctionId) !=
                Kite::SDK::EditorPanelStatus::Ok ||
            newJunctionId == 0u) {
            return false;
        }
        if (RuntimeSvc->SetTransform) {
            Kite::SDK::Transform jXf{};
            std::copy(candidate.SnappedWorldPos, candidate.SnappedWorldPos + 3, jXf.Position);
            jXf.Rotation[0] = 1.0f; jXf.Rotation[1] = 0.0f; jXf.Rotation[2] = 0.0f; jXf.Rotation[3] = 0.0f;
            jXf.Scale[0] = 1.0f; jXf.Scale[1] = 1.0f; jXf.Scale[2] = 1.0f;
            (void)RuntimeSvc->SetTransform(RuntimeSvc->User, EditorOwner, {sceneId, newJunctionId}, &jXf);
        }
        void* jComp = RuntimeSvc->GetComponent(
            RuntimeSvc->User, EditorOwner, {sceneId, newJunctionId}, "kite.spline/Junction");
        if (!jComp) return false;

        float otherWidth = 8.0f;
        if (void* otherComp = RuntimeSvc->GetComponent(
                RuntimeSvc->User, EditorOwner, {sceneId, candidate.TargetEntityUUID}, "kite.spline/Spline")) {
            if (float* ow = kite_spline_width(otherComp)) otherWidth = std::max(0.5f, *ow);
        }
        UpsertJunctionArm(jComp, candidate.TargetEntityUUID, candidate.TargetAttachEnd, otherWidth);
        UpsertJunctionArm(jComp, selfSplineEntityId, static_cast<std::uint8_t>(attachEnd ? 1u : 0u), selfWidth);
        (void)kite_junction_snap_connected_arms(jComp);
        kite_junction_rebuild_now(jComp);
        return true;
    }

    return false;
}

void AppendMagneticSnapOverlay(const MagneticSnapCandidate& candidate,
                               std::vector<Kite::SDK::DebugLineDesc>& overlayLines) {
    if (candidate.Kind == MagneticSnapKind::None) return;
    static constexpr float kJunctionSnapCol[4]{0.98f, 0.72f, 0.22f, 1.0f};
    static constexpr float kEndpointSnapCol[4]{0.20f, 0.90f, 0.98f, 1.0f};
    const float* col = (candidate.Kind == MagneticSnapKind::Junction) ? kJunctionSnapCol : kEndpointSnapCol;
    const float* p = candidate.SnappedWorldPos;
    AppendCircleRing(overlayLines, p, 1.0f, 24u, col, false);
    AppendCircleRing(overlayLines, p, 1.35f, 24u, col, false);
    const float guideStart[3]{
        p[0] - candidate.TargetTangentDir[0] * 3.0f,
        p[1] - candidate.TargetTangentDir[1] * 3.0f,
        p[2] - candidate.TargetTangentDir[2] * 3.0f
    };
    const float guideEnd[3]{
        p[0] + candidate.TargetTangentDir[0] * 3.0f,
        p[1] + candidate.TargetTangentDir[1] * 3.0f,
        p[2] + candidate.TargetTangentDir[2] * 3.0f
    };
    AppendDashedLine(overlayLines, guideStart, guideEnd, 6u, col, false);
}

} // namespace KiteSpline::Editor
