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

bool IsPointSelected(std::uint32_t idx) {
    if (idx == ToolState.SelectedPoint) return true;
    return std::find(ToolState.SelectedPoints.begin(), ToolState.SelectedPoints.end(), idx) !=
           ToolState.SelectedPoints.end();
}

void SelectSinglePoint(std::uint32_t idx) {
    ToolState.SelectedPoint = idx;
    ToolState.SelectedPoints.assign(1u, idx);
    ToolState.SelectedHandle = DragHandleKind::Point;
}

void MoveSelectedPointsByDelta(void* comp, const float deltaLocal[3]) {
    if (!comp || !deltaLocal) return;
    const std::uint32_t count = kite_spline_get_point_count(comp);
    if (count == 0u) return;
    std::vector<std::uint32_t> targets = ToolState.SelectedPoints;
    if (ToolState.SelectedPoint < count &&
        std::find(targets.begin(), targets.end(), ToolState.SelectedPoint) == targets.end()) {
        targets.push_back(ToolState.SelectedPoint);
    }
    std::sort(targets.begin(), targets.end());
    targets.erase(std::unique(targets.begin(), targets.end()), targets.end());
    for (std::uint32_t idx : targets) {
        if (idx >= count) continue;
        float pos[3]{};
        if (kite_spline_get_point(comp, idx, pos, nullptr, nullptr, nullptr, nullptr)) {
            pos[0] += deltaLocal[0];
            pos[1] += deltaLocal[1];
            pos[2] += deltaLocal[2];
            kite_spline_set_point(comp, idx, pos, nullptr, nullptr,
                                  -1.0f, std::numeric_limits<float>::quiet_NaN());
        }
    }
}

std::uint64_t g_LastCaptureScene = 0u;
std::uint64_t g_LastCaptureSelected = 0u;

} // namespace

bool ToolIsActive(void*, std::uint64_t sceneId, std::uint64_t selectedEntityUUID) {
    g_LastCaptureScene = sceneId;
    g_LastCaptureSelected = selectedEntityUUID;
    return FindSelectedSplineComponent(sceneId, selectedEntityUUID) != nullptr ||
           IsJunctionToolActive(sceneId, selectedEntityUUID);
}

bool ToolWantsCapture(void*, std::uint64_t sceneId, const Kite::SDK::ViewportMouseStatePOD* mouse) {
    if (!mouse) return false;
    if (ToolState.ActiveDrag != DragHandleKind::None || ToolState.GizmoActiveLastFrame) return true;
    if (JunctionToolWantsCapture(sceneId, mouse)) return true;
    if ((mouse->KeyFlags & Kite::SDK::kViewportKeyFlagDeletePressed) != 0u) return true;
    if ((mouse->ShiftHeld != 0u || mouse->CtrlHeld != 0u) && mouse->LeftPressed != 0u) return true;
    if (mouse->AltHeld != 0u && mouse->LeftPressed != 0u && g_LastCaptureScene == sceneId && g_LastCaptureSelected != 0u) {
        if (void* comp = FindSelectedSplineComponent(sceneId, g_LastCaptureSelected)) {
            Kite::SDK::Transform xf{};
            GetEntityWorldTransform(sceneId, g_LastCaptureSelected, xf);
            std::uint32_t hitIdx = 0u;
            float hitY = 0.0f;
            return PickControlPointHandle(comp, xf, *mouse, hitIdx, hitY);
        }
    }
    return false;
}

bool ToolOnViewportEvent(void*,
                         std::uint64_t sceneId,
                         std::uint64_t selectedEntityUUID,
                         const Kite::SDK::ViewportMouseStatePOD* mouse) {
    if (!mouse) return false;
    void* comp = FindSelectedSplineComponent(sceneId, selectedEntityUUID);
    if (!comp) {
        ToolState.ActiveDrag = DragHandleKind::None;
        ToolState.DragStartSnapshot.clear();
        return JunctionToolOnViewportEvent(sceneId, selectedEntityUUID, mouse);
    }

    Kite::SDK::Transform entityXf{};
    GetEntityWorldTransform(sceneId, selectedEntityUUID, entityXf);
    const std::uint32_t count = kite_spline_get_point_count(comp);
    const std::uint32_t mode = kite_spline_get_mode(comp);

    if ((mouse->KeyFlags & Kite::SDK::kViewportKeyFlagEscapePressed) != 0u) {
        ToolState.ActiveDrag = DragHandleKind::None;
        ToolState.SelectedHandle = DragHandleKind::Point;
        ToolState.DragStartSnapshot.clear();
        ToolState.SelectedPoints.clear();
        if (count > 0u) {
            ToolState.SelectedPoint = std::min(ToolState.SelectedPoint, count - 1u);
            ToolState.SelectedPoints.push_back(ToolState.SelectedPoint);
        }
        return false;
    }

    if ((mouse->KeyFlags & Kite::SDK::kViewportKeyFlagDeletePressed) != 0u && count > 2u) {
        std::vector<std::uint32_t> targets = ToolState.SelectedPoints;
        if (ToolState.SelectedPoint < count &&
            std::find(targets.begin(), targets.end(), ToolState.SelectedPoint) == targets.end()) {
            targets.push_back(ToolState.SelectedPoint);
        }
        std::sort(targets.rbegin(), targets.rend());
        targets.erase(std::unique(targets.begin(), targets.end()), targets.end());

        std::string before = CaptureSnapshot(comp);
        std::uint32_t curCount = count;
        bool removedAny = false;
        for (std::uint32_t idx : targets) {
            if (curCount <= 2u) break;
            if (idx < curCount && kite_spline_remove_point(comp, idx)) {
                --curCount;
                removedAny = true;
            }
        }
        if (removedAny) {
            SelectSinglePoint(std::min(ToolState.SelectedPoint, curCount - 1u));
            kite_spline_notify_modified(comp);
            std::string after = CaptureSnapshot(comp);
            PushUndoSnapshot(sceneId, selectedEntityUUID, "Delete Spline Point", std::move(before), after);
            ToolState.UndoAnchor = {sceneId, selectedEntityUUID, comp, std::move(after)};
            return true;
        }
    }

    if (mouse->LeftPressed != 0u) {
        const float defaultPlaneY = ComputeDefaultPlaneY(comp, entityXf);

        if (mouse->ShiftHeld != 0u) {
            float worldHit[3]{};
            if (RaycastOrGroundPlane(sceneId, *mouse, defaultPlaneY, worldHit)) {
                if (ToolState.SnapMode == SurfaceSnapMode::Terrain) {
                    SnapPointToTerrainWorld(sceneId, worldHit);
                }
                MagneticSnapCandidate magSnap{};
                const bool snapped = EvaluateMagneticSnap(sceneId, selectedEntityUUID, count, count + 1u, worldHit, magSnap);
                if (snapped) {
                    std::copy(magSnap.SnappedWorldPos, magSnap.SnappedWorldPos + 3, worldHit);
                }
                float localPt[3]{};
                WorldToLocal(entityXf, worldHit, localPt);
                std::string before = CaptureSnapshot(comp);
                if (kite_spline_insert_point(comp, count, localPt)) {
                    SelectSinglePoint(count);
                    if (snapped) {
                        (void)CommitMagneticSnapBinding(sceneId, selectedEntityUUID, comp, 1u, magSnap);
                    }
                    kite_spline_notify_modified(comp);
                    std::string after = CaptureSnapshot(comp);
                    PushUndoSnapshot(sceneId, selectedEntityUUID,
                                     snapped ? "Spline Add Point (Snapped)" : "Spline Add Point",
                                     std::move(before), after);
                    ToolState.UndoAnchor = {sceneId, selectedEntityUUID, comp, std::move(after)};
                    ToolState.ActiveMagneticSnap = {};
                    return true;
                }
            }
            return false;
        }

        if (mouse->CtrlHeld != 0u) {
            // 1. Check control point toggle-select first if Ctrl+Click lands right on a knot
            std::uint32_t hitIdx = UINT32_MAX;
            float hitY = 0.0f;
            if (PickControlPointHandle(comp, entityXf, *mouse, hitIdx, hitY)) {
                ToolState.SelectedPoint = hitIdx;
                ToolState.SelectedHandle = DragHandleKind::Point;
                const auto it = std::find(ToolState.SelectedPoints.begin(), ToolState.SelectedPoints.end(), hitIdx);
                if (it != ToolState.SelectedPoints.end() && ToolState.SelectedPoints.size() > 1u) {
                    ToolState.SelectedPoints.erase(it);
                } else if (it == ToolState.SelectedPoints.end()) {
                    ToolState.SelectedPoints.push_back(hitIdx);
                }
                return true;
            }
            // 2. Mid-segment split along closest curve distance
            float worldHit[3]{};
            if (RaycastOrGroundPlane(sceneId, *mouse, defaultPlaneY, worldHit)) {
                float localHit[3]{}, closestLocal[3]{};
                float splitDist = 0.0f;
                WorldToLocal(entityXf, worldHit, localHit);
                if (kite_spline_closest_local_distance(comp, localHit, &splitDist, closestLocal)) {
                    std::string before = CaptureSnapshot(comp);
                    std::uint32_t insertedIdx = 0u;
                    if (kite_spline_split_at_distance(comp, splitDist, &insertedIdx)) {
                        SelectSinglePoint(insertedIdx);
                        kite_spline_notify_modified(comp);
                        std::string after = CaptureSnapshot(comp);
                        PushUndoSnapshot(sceneId, selectedEntityUUID, "Spline Split Segment", std::move(before), after);
                        ToolState.UndoAnchor = {sceneId, selectedEntityUUID, comp, std::move(after)};
                        return true;
                    }
                }
            }
            return false;
        }

        // Check TangentIn / TangentOut handle pick first for selected knot in Bezier/Hermite modes
        if (!ToolState.GizmoActiveLastFrame && (mode == 2u || mode == 3u) && ToolState.SelectedPoint < count) {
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
                const bool hitIn = (dIn <= rIn);
                const bool hitOut = (dOut <= rOut);
                if (hitIn || hitOut) {
                    const bool chooseOut = hitOut && (!hitIn || dOut <= dIn);
                    ToolState.ActiveDrag = chooseOut ? DragHandleKind::TangentOut : DragHandleKind::TangentIn;
                    ToolState.SelectedHandle = ToolState.ActiveDrag;
                    ToolState.DragPlaneY = chooseOut ? wOut[1] : wIn[1];
                    ToolState.IsExtrudeDrag = false;
                    ToolState.DragStartSnapshot = CaptureSnapshot(comp);
                    return true;
                }
            }
        }

        // Width Left/Right & Bank/Roll Arc handles on selected knot
        if (!ToolState.GizmoActiveLastFrame && ToolState.SelectedPoint < count) {
            float handleW[3]{};
            const DragHandleKind wrHit = PickWidthOrRollHandle(comp, entityXf, ToolState.SelectedPoint, *mouse, handleW);
            if (wrHit != DragHandleKind::None) {
                float originW[3]{}, rightW[3]{}, upW[3]{}, tanW[3]{};
                float w = 8.0f, r = 0.0f;
                if (ComputeKnotWorldFrame(comp, entityXf, ToolState.SelectedPoint, originW, rightW, upW, tanW, w, r)) {
                    ToolState.ActiveDrag = wrHit;
                    ToolState.SelectedHandle = wrHit;
                    ToolState.DragPlaneY = handleW[1];
                    ToolState.DragStartWidth = w;
                    ToolState.DragStartRollDeg = r;
                    std::copy(originW, originW + 3, ToolState.DragStartWorldPos);
                    std::copy(rightW, rightW + 3, ToolState.DragStartRight);
                    std::copy(upW, upW + 3, ToolState.DragStartUp);
                    ToolState.DragStartSnapshot = CaptureSnapshot(comp);
                    return true;
                }
            }
        }

        // Control point picking (+ Alt+Drag extrude)
        if (!ToolState.GizmoActiveLastFrame) {
            std::uint32_t hitIdx = UINT32_MAX;
            float hitY = 0.0f;
            if (PickControlPointHandle(comp, entityXf, *mouse, hitIdx, hitY)) {
                ToolState.IsExtrudeDrag = false;
                if (mouse->AltHeld != 0u) {
                    float localPt[3]{};
                    if (kite_spline_get_point(comp, hitIdx, localPt, nullptr, nullptr, nullptr, nullptr)) {
                        ToolState.DragStartSnapshot = CaptureSnapshot(comp);
                        const std::uint32_t insertAt = (hitIdx + 1u == count) ? count : (hitIdx + 1u);
                        if (kite_spline_insert_point(comp, insertAt, localPt)) {
                            SelectSinglePoint(insertAt);
                            ToolState.ActiveDrag = DragHandleKind::Point;
                            ToolState.DragPlaneY = hitY;
                            ToolState.IsExtrudeDrag = true;
                            kite_spline_notify_modified(comp);
                            return true;
                        }
                        ToolState.DragStartSnapshot.clear();
                    }
                }
                SelectSinglePoint(hitIdx);
                ToolState.ActiveDrag = DragHandleKind::Point;
                ToolState.DragPlaneY = hitY;
                ToolState.DragStartSnapshot = CaptureSnapshot(comp);
                return true;
            }
        }
    }

    if (ToolState.ActiveDrag != DragHandleKind::None && mouse->LeftDown != 0u && ToolState.SelectedPoint < count) {
        float worldPt[3]{};
        bool haveWorld = false;
        if (ToolState.ActiveDrag == DragHandleKind::Point && ToolState.SnapMode == SurfaceSnapMode::AnySurface &&
            ViewportToolsSvc && ViewportToolsSvc->RaycastViewport) {
            Kite::SDK::ViewportRayHitPOD hit{};
            if (ViewportToolsSvc->RaycastViewport(
                    ViewportToolsSvc->User, EditorOwner, sceneId,
                    mouse->RayOrigin, mouse->RayDirection, 5000.0f, &hit) ==
                    Kite::SDK::EditorViewportToolStatus::Ok &&
                hit.Hit) {
                worldPt[0] = hit.Position[0]; worldPt[1] = hit.Position[1]; worldPt[2] = hit.Position[2];
                haveWorld = true;
            }
        }
        if (!haveWorld) {
            const float dy = mouse->RayDirection[1];
            if (std::abs(dy) > 1e-5f) {
                const float t = (ToolState.DragPlaneY - mouse->RayOrigin[1]) / dy;
                if (t > 0.0f && t < 5000.0f) {
                    worldPt[0] = mouse->RayOrigin[0] + mouse->RayDirection[0] * t;
                    worldPt[1] = ToolState.DragPlaneY;
                    worldPt[2] = mouse->RayOrigin[2] + mouse->RayDirection[2] * t;
                    haveWorld = true;
                }
            }
        }
        if (haveWorld) {
            if (ToolState.ActiveDrag == DragHandleKind::Point && ToolState.SnapMode == SurfaceSnapMode::Terrain) {
                SnapPointToTerrainWorld(sceneId, worldPt);
            }
            if (ToolState.ActiveDrag == DragHandleKind::Point) {
                MagneticSnapCandidate magSnap{};
                if (EvaluateMagneticSnap(sceneId, selectedEntityUUID, ToolState.SelectedPoint, count, worldPt, magSnap)) {
                    ToolState.ActiveMagneticSnap = magSnap;
                    std::copy(magSnap.SnappedWorldPos, magSnap.SnappedWorldPos + 3, worldPt);
                } else {
                    ToolState.ActiveMagneticSnap = {};
                }
            } else {
                ToolState.ActiveMagneticSnap = {};
            }
            float localTarget[3]{};
            WorldToLocal(entityXf, worldPt, localTarget);
            if (ToolState.ActiveDrag == DragHandleKind::Point) {
                float curLocal[3]{};
                if (kite_spline_get_point(comp, ToolState.SelectedPoint, curLocal, nullptr, nullptr, nullptr, nullptr)) {
                    const float deltaLocal[3]{
                        localTarget[0] - curLocal[0],
                        localTarget[1] - curLocal[1],
                        localTarget[2] - curLocal[2]
                    };
                    if (ToolState.ProportionalEditEnabled) {
                        ApplyProportionalKnotDelta(comp, ToolState.SelectedPoint, deltaLocal, 0.0f, 0.0f,
                                                   ToolState.ProportionalRadius);
                    } else {
                        MoveSelectedPointsByDelta(comp, deltaLocal);
                    }
                } else {
                    kite_spline_set_point(comp, ToolState.SelectedPoint, localTarget, nullptr, nullptr,
                                          -1.0f, std::numeric_limits<float>::quiet_NaN());
                }
            } else if (ToolState.ActiveDrag == DragHandleKind::WidthLeft ||
                       ToolState.ActiveDrag == DragHandleKind::WidthRight) {
                const float dx = worldPt[0] - ToolState.DragStartWorldPos[0];
                const float dy = worldPt[1] - ToolState.DragStartWorldPos[1];
                const float dz = worldPt[2] - ToolState.DragStartWorldPos[2];
                const float proj = dx * ToolState.DragStartRight[0] +
                                   dy * ToolState.DragStartRight[1] +
                                   dz * ToolState.DragStartRight[2];
                const float nextWidth = std::clamp(std::abs(proj) * 2.0f, 0.5f, 200.0f);
                float curWidth = ToolState.DragStartWidth;
                (void)kite_spline_get_point(comp, ToolState.SelectedPoint, nullptr, nullptr, nullptr, &curWidth, nullptr);
                if (ToolState.ProportionalEditEnabled) {
                    ApplyProportionalKnotDelta(comp, ToolState.SelectedPoint, nullptr, nextWidth - curWidth, 0.0f,
                                               ToolState.ProportionalRadius);
                } else {
                    kite_spline_set_point(comp, ToolState.SelectedPoint, nullptr, nullptr, nullptr,
                                          nextWidth, std::numeric_limits<float>::quiet_NaN());
                }
            } else if (ToolState.ActiveDrag == DragHandleKind::RollArc) {
                const float dx = worldPt[0] - ToolState.DragStartWorldPos[0];
                const float dy = worldPt[1] - ToolState.DragStartWorldPos[1];
                const float dz = worldPt[2] - ToolState.DragStartWorldPos[2];
                const float horiz = dx * ToolState.DragStartRight[0] +
                                    dy * ToolState.DragStartRight[1] +
                                    dz * ToolState.DragStartRight[2];
                const float vert = dx * ToolState.DragStartUp[0] +
                                   dy * ToolState.DragStartUp[1] +
                                   dz * ToolState.DragStartUp[2];
                const float nextRoll = std::clamp(std::atan2(horiz, std::max(0.05f, vert)) * 57.2957795f, -60.0f, 60.0f);
                float curRoll = ToolState.DragStartRollDeg;
                (void)kite_spline_get_point(comp, ToolState.SelectedPoint, nullptr, nullptr, nullptr, nullptr, &curRoll);
                if (ToolState.ProportionalEditEnabled) {
                    ApplyProportionalKnotDelta(comp, ToolState.SelectedPoint, nullptr, 0.0f, nextRoll - curRoll,
                                               ToolState.ProportionalRadius);
                } else {
                    kite_spline_set_point(comp, ToolState.SelectedPoint, nullptr, nullptr, nullptr,
                                          -1.0f, nextRoll);
                }
            } else {
                float knotLocal[3]{};
                if (kite_spline_get_point(comp, ToolState.SelectedPoint, knotLocal, nullptr, nullptr, nullptr, nullptr)) {
                    const float handleVec[3]{
                        localTarget[0] - knotLocal[0],
                        localTarget[1] - knotLocal[1],
                        localTarget[2] - knotLocal[2]
                    };
                    kite_spline_set_point_tangent_handle(
                        comp, ToolState.SelectedPoint, ToolState.ActiveDrag == DragHandleKind::TangentOut, handleVec);
                }
            }
            kite_spline_notify_modified_preview(comp, true);
        }
        return true;
    }

    if (ToolState.ActiveDrag != DragHandleKind::None && mouse->LeftReleased != 0u) {
        const bool hadPointDrag = (ToolState.ActiveDrag == DragHandleKind::Point);
        const bool hadWidthDrag = (ToolState.ActiveDrag == DragHandleKind::WidthLeft ||
                                   ToolState.ActiveDrag == DragHandleKind::WidthRight);
        const bool hadRollDrag = (ToolState.ActiveDrag == DragHandleKind::RollArc);
        bool boundJunction = false;
        if (hadPointDrag && ToolState.ActiveMagneticSnap.Kind != MagneticSnapKind::None) {
            const std::uint32_t attachEnd = (ToolState.SelectedPoint == 0u) ? 0u : 1u;
            boundJunction = CommitMagneticSnapBinding(
                sceneId, selectedEntityUUID, comp, attachEnd, ToolState.ActiveMagneticSnap);
        }
        kite_spline_notify_modified_preview(comp, false);
        const char* label = boundJunction
            ? "Snap Spline Endpoint to Junction"
            : (hadWidthDrag
                   ? "Edit Spline Width"
                   : (hadRollDrag
                          ? "Edit Spline Bank/Roll"
                          : (ToolState.IsExtrudeDrag
                                 ? "Extrude Spline Point"
                                 : (hadPointDrag ? "Move Spline Point" : "Edit Spline Tangent"))));
        ToolState.ActiveDrag = DragHandleKind::None;
        ToolState.IsExtrudeDrag = false;
        ToolState.ActiveMagneticSnap = {};
        std::string after = CaptureSnapshot(comp);
        PushUndoSnapshot(sceneId, selectedEntityUUID, label, std::move(ToolState.DragStartSnapshot), after);
        ToolState.DragStartSnapshot.clear();
        ToolState.UndoAnchor = {sceneId, selectedEntityUUID, comp, std::move(after)};
        return true;
    }

    return false;
}

void ToolOnDrawOverlay(void*,
                       std::uint64_t sceneId,
                       std::uint64_t selectedEntityUUID,
                       const Kite::SDK::ViewportMouseStatePOD* mouse) {
    if (!ViewportToolsSvc) return;
    void* comp = FindSelectedSplineComponent(sceneId, selectedEntityUUID);
    if (!comp) {
        JunctionToolOnDrawOverlay(sceneId, selectedEntityUUID, mouse);
        return;
    }

    Kite::SDK::Transform entityXf{};
    GetEntityWorldTransform(sceneId, selectedEntityUUID, entityXf);
    const std::uint32_t count = kite_spline_get_point_count(comp);
    const std::uint32_t mode = kite_spline_get_mode(comp);

    // 1. Batched interpolated curve, width corridor & direction chevrons via DrawOverlayLines
    constexpr std::uint32_t kMaxCurveSamples = 128u;
    std::vector<float> posBuf(kMaxCurveSamples * 3u);
    std::vector<float> rightBuf(kMaxCurveSamples * 3u);
    std::vector<float> tanBuf(kMaxCurveSamples * 3u);
    std::vector<float> widthBuf(kMaxCurveSamples);
    const std::uint32_t sampled = kite_spline_sample_curve_polyline(
        comp, kMaxCurveSamples, posBuf.data(), rightBuf.data(), tanBuf.data(), widthBuf.data());

    std::vector<Kite::SDK::DebugLineDesc> overlayLines;
    if (sampled >= 2u) {
        overlayLines.reserve(sampled * 4u);
        static constexpr float kCurveCol[4]{0.15f, 0.85f, 1.0f, 1.0f};
        static constexpr float kCorridorCol[4]{0.10f, 0.65f, 0.55f, 0.75f};
        static constexpr float kChevronCol[4]{0.95f, 0.90f, 0.25f, 1.0f};
        const std::uint32_t chevronStride = std::max<std::uint32_t>(1u, sampled / 12u);

        float prevW[3]{}, prevL[3]{}, prevR[3]{};
        for (std::uint32_t i = 0u; i < sampled; ++i) {
            const float* lp = &posBuf[i * 3u];
            const float* lr = &rightBuf[i * 3u];
            const float* lt = &tanBuf[i * 3u];
            const float hw = widthBuf[i] * 0.5f;
            const float liftY = 0.04f;
            const float localCenter[3]{lp[0], lp[1] + liftY, lp[2]};
            const float localLeft[3]{lp[0] - lr[0] * hw, lp[1] - lr[1] * hw + liftY, lp[2] - lr[2] * hw};
            const float localRight[3]{lp[0] + lr[0] * hw, lp[1] + lr[1] * hw + liftY, lp[2] + lr[2] * hw};

            float wCenter[3]{}, wLeft[3]{}, wRight[3]{};
            LocalToWorld(entityXf, localCenter, wCenter);
            LocalToWorld(entityXf, localLeft, wLeft);
            LocalToWorld(entityXf, localRight, wRight);

            if (i > 0u) {
                AppendDebugLine(overlayLines, prevW, wCenter, kCurveCol, true);
                AppendDebugLine(overlayLines, prevL, wLeft, kCorridorCol, true);
                AppendDebugLine(overlayLines, prevR, wRight, kCorridorCol, true);
            }
            if ((i % chevronStride) == 0u) {
                const float cLen = std::clamp(hw * 0.45f, 0.4f, 1.6f);
                const float tipL[3]{lp[0] + lt[0] * cLen * 0.5f, lp[1] + lt[1] * cLen * 0.5f + liftY, lp[2] + lt[2] * cLen * 0.5f};
                const float wingLL[3]{lp[0] - lt[0] * cLen * 0.5f - lr[0] * cLen * 0.6f, lp[1] - lt[1] * cLen * 0.5f - lr[1] * cLen * 0.6f + liftY, lp[2] - lt[2] * cLen * 0.5f - lr[2] * cLen * 0.6f};
                const float wingRL[3]{lp[0] - lt[0] * cLen * 0.5f + lr[0] * cLen * 0.6f, lp[1] - lt[1] * cLen * 0.5f + lr[1] * cLen * 0.6f + liftY, lp[2] - lt[2] * cLen * 0.5f + lr[2] * cLen * 0.6f};
                float wTip[3]{}, wWL[3]{}, wWR[3]{};
                LocalToWorld(entityXf, tipL, wTip);
                LocalToWorld(entityXf, wingLL, wWL);
                LocalToWorld(entityXf, wingRL, wWR);
                AppendDebugLine(overlayLines, wWL, wTip, kChevronCol, true);
                AppendDebugLine(overlayLines, wWR, wTip, kChevronCol, true);
            }
            std::copy(wCenter, wCenter + 3, prevW);
            std::copy(wLeft, wLeft + 3, prevL);
            std::copy(wRight, wRight + 3, prevR);
        }
    }

    // 2. Control points & X-Ray tangent arms
    static constexpr float kColSel[4]{1.0f, 0.85f, 0.15f, 1.0f};
    static constexpr float kColNorm[4]{0.2f, 0.85f, 1.0f, 1.0f};
    static constexpr float kColTan[4]{0.95f, 0.4f, 0.9f, 1.0f};

    for (std::uint32_t i = 0u; i < count; ++i) {
        float localPt[3]{}, tin[3]{}, tout[3]{};
        if (!kite_spline_get_point(comp, i, localPt, tin, tout, nullptr, nullptr)) continue;
        float worldPt[3]{};
        LocalToWorld(entityXf, localPt, worldPt);
        const bool selected = IsPointSelected(i);
        if (ViewportToolsSvc->DrawGizmoHandle) {
            ViewportToolsSvc->DrawGizmoHandle(ViewportToolsSvc->User, EditorOwner, sceneId, worldPt,
                                              selected ? 0.45f : 0.3f, selected ? kColSel : kColNorm, 0u);
        }
        const bool isPrimarySelected = (i == ToolState.SelectedPoint);
        if (isPrimarySelected && (mode == 2u || mode == 3u)) {
            const float localIn[3]{localPt[0] + tin[0], localPt[1] + tin[1], localPt[2] + tin[2]};
            const float localOut[3]{localPt[0] + tout[0], localPt[1] + tout[1], localPt[2] + tout[2]};
            float wIn[3]{}, wOut[3]{};
            LocalToWorld(entityXf, localIn, wIn);
            LocalToWorld(entityXf, localOut, wOut);
            AppendDebugLine(overlayLines, worldPt, wIn, kColTan, false);
            AppendDebugLine(overlayLines, worldPt, wOut, kColTan, false);
            if (ViewportToolsSvc->DrawGizmoHandle) {
                const bool inSel = (ToolState.SelectedHandle == DragHandleKind::TangentIn);
                const bool outSel = (ToolState.SelectedHandle == DragHandleKind::TangentOut);
                ViewportToolsSvc->DrawGizmoHandle(ViewportToolsSvc->User, EditorOwner, sceneId, wIn,
                                                  inSel ? 0.28f : 0.2f, inSel ? kColSel : kColTan, 2u);
                ViewportToolsSvc->DrawGizmoHandle(ViewportToolsSvc->User, EditorOwner, sceneId, wOut,
                                                  outSel ? 0.28f : 0.2f, outSel ? kColSel : kColTan, 2u);
            }
        }
    }

    if (ToolState.SelectedPoint < count) {
        DrawWidthAndRollHandlesOverlay(sceneId, comp, entityXf, ToolState.SelectedPoint, overlayLines);
    }

    DrawHoverAndSnapPreviewOverlay(sceneId, comp, entityXf, mouse, overlayLines);

    if (!overlayLines.empty() && HasViewportToolDrawOverlayLines()) {
        ViewportToolsSvc->DrawOverlayLines(ViewportToolsSvc->User, EditorOwner, sceneId,
                                           overlayLines.data(), static_cast<std::uint32_t>(overlayLines.size()));
    }

    // 3. Host 3D XYZ gizmo on active selected handle (Point or TangentIn/TangentOut with coalesced Undo)
    if (ToolState.ActiveDrag == DragHandleKind::None && ToolState.SelectedPoint < count &&
        HasViewportToolManipulatePointGizmo()) {
        float localPt[3]{}, tin[3]{}, tout[3]{};
        if (kite_spline_get_point(comp, ToolState.SelectedPoint, localPt, tin, tout, nullptr, nullptr)) {
            const bool editingTangent =
                (mode == 2u || mode == 3u) &&
                (ToolState.SelectedHandle == DragHandleKind::TangentIn ||
                 ToolState.SelectedHandle == DragHandleKind::TangentOut);
            const bool editingOutTangent = (ToolState.SelectedHandle == DragHandleKind::TangentOut);
            const float* tanOffset = editingOutTangent ? tout : tin;
            const float targetLocal[3]{
                editingTangent ? (localPt[0] + tanOffset[0]) : localPt[0],
                editingTangent ? (localPt[1] + tanOffset[1]) : localPt[1],
                editingTangent ? (localPt[2] + tanOffset[2]) : localPt[2]
            };

            float worldTarget[3]{};
            LocalToWorld(entityXf, targetLocal, worldTarget);
            std::uint8_t gizActive = 0u, gizFinished = 0u;
            const bool gizChanged = ViewportToolsSvc->ManipulatePointGizmo(
                ViewportToolsSvc->User, EditorOwner, sceneId, 0u, worldTarget, &gizActive, &gizFinished);
            ToolState.GizmoActiveLastFrame = (gizActive != 0u);
            if ((gizActive != 0u || gizChanged) && ToolState.GizmoDragStartSnapshot.empty()) {
                ToolState.GizmoDragStartSnapshot = CaptureSnapshot(comp);
            }
            if (gizChanged) {
                if (!editingTangent && ToolState.SnapMode == SurfaceSnapMode::Terrain) {
                    SnapPointToTerrainWorld(sceneId, worldTarget);
                }
                if (!editingTangent) {
                    MagneticSnapCandidate magSnap{};
                    if (EvaluateMagneticSnap(sceneId, selectedEntityUUID, ToolState.SelectedPoint, count, worldTarget, magSnap)) {
                        ToolState.ActiveMagneticSnap = magSnap;
                        std::copy(magSnap.SnappedWorldPos, magSnap.SnappedWorldPos + 3, worldTarget);
                    } else {
                        ToolState.ActiveMagneticSnap = {};
                    }
                }
                float nextLocal[3]{};
                WorldToLocal(entityXf, worldTarget, nextLocal);
                if (editingTangent) {
                    const float handleVec[3]{
                        nextLocal[0] - localPt[0],
                        nextLocal[1] - localPt[1],
                        nextLocal[2] - localPt[2]
                    };
                    kite_spline_set_point_tangent_handle(comp, ToolState.SelectedPoint, editingOutTangent, handleVec);
                } else {
                    const float deltaLocal[3]{
                        nextLocal[0] - localPt[0],
                        nextLocal[1] - localPt[1],
                        nextLocal[2] - localPt[2]
                    };
                    if (ToolState.ProportionalEditEnabled) {
                        ApplyProportionalKnotDelta(comp, ToolState.SelectedPoint, deltaLocal, 0.0f, 0.0f,
                                                   ToolState.ProportionalRadius);
                    } else {
                        MoveSelectedPointsByDelta(comp, deltaLocal);
                    }
                }
                kite_spline_notify_modified_preview(comp, true);
            }
            if (gizFinished != 0u && !ToolState.GizmoDragStartSnapshot.empty()) {
                bool boundJunction = false;
                if (!editingTangent && ToolState.ActiveMagneticSnap.Kind != MagneticSnapKind::None) {
                    const std::uint32_t attachEnd = (ToolState.SelectedPoint == 0u) ? 0u : 1u;
                    boundJunction = CommitMagneticSnapBinding(
                        sceneId, selectedEntityUUID, comp, attachEnd, ToolState.ActiveMagneticSnap);
                }
                kite_spline_notify_modified_preview(comp, false);
                ToolState.ActiveMagneticSnap = {};
                std::string after = CaptureSnapshot(comp);
                const char* undoLabel = boundJunction
                    ? "Snap Spline Endpoint to Junction (Gizmo)"
                    : (editingTangent ? "Edit Spline Tangent (Gizmo)" : "Move Spline Point (Gizmo)");
                PushUndoSnapshot(sceneId, selectedEntityUUID, undoLabel,
                                 std::move(ToolState.GizmoDragStartSnapshot), after);
                ToolState.GizmoDragStartSnapshot.clear();
                ToolState.UndoAnchor = {sceneId, selectedEntityUUID, comp, std::move(after)};
            } else if (gizActive == 0u && !gizChanged) {
                ToolState.GizmoDragStartSnapshot.clear();
                ToolState.ActiveMagneticSnap = {};
            }
        }
    } else {
        ToolState.GizmoActiveLastFrame = false;
    }
}

void OnSplineModeDeactivated(void*, const Kite::SDK::EditorPanelContextPOD* ctx) {
    if (ToolState.ActiveDrag != DragHandleKind::None && ctx) {
        if (void* comp = FindSelectedSplineComponent(ctx->ActiveSceneId, ctx->PrimaryTargetEntityUUID)) {
            PushUndoSnapshot(ctx->ActiveSceneId, ctx->PrimaryTargetEntityUUID,
                             "Move Spline Point", std::move(ToolState.DragStartSnapshot), CaptureSnapshot(comp));
        }
    }
    if (!ToolState.GizmoDragStartSnapshot.empty() && ctx) {
        if (void* comp = FindSelectedSplineComponent(ctx->ActiveSceneId, ctx->PrimaryTargetEntityUUID)) {
            PushUndoSnapshot(ctx->ActiveSceneId, ctx->PrimaryTargetEntityUUID,
                             "Move Spline Point (Gizmo)", std::move(ToolState.GizmoDragStartSnapshot), CaptureSnapshot(comp));
        }
    }
    ToolState.ActiveDrag = DragHandleKind::None;
    ToolState.SelectedHandle = DragHandleKind::Point;
    ToolState.Hover = {};
    ToolState.ActiveMagneticSnap = {};
    ToolState.GizmoActiveLastFrame = false;
    ToolState.IsExtrudeDrag = false;
    ToolState.DragStartSnapshot.clear();
    ToolState.GizmoDragStartSnapshot.clear();
    JunctionToolOnDeactivated(ctx);
}

} // namespace KiteSpline::Editor
