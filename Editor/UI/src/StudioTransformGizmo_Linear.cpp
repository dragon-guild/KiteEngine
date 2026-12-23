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

#include "StudioTransformGizmoInternal.hpp"
#include <Kite/EditorTheme.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

namespace Kite::StudioGizmoInternal {

namespace {

    struct PlaneDef {
        int A;
        int B;
        int N;
        StudioGizmoHandle Handle;
        bool Visible = false;
        std::array<ImVec2, 4> Quad{};
    };

    void BuildPlanarQuads(const glm::mat4& vp,
                          const ImVec2& imgMin,
                          const ImVec2& imgSize,
                          const glm::vec3& worldPos,
                          const std::array<glm::vec3, 3>& axes,
                          const glm::vec3& toCam,
                          float p0,
                          float p1,
                          std::array<PlaneDef, 3>& planes) {
        for (auto& pl : planes) {
            if (std::abs(glm::dot(axes[pl.N], toCam)) < 0.16f) continue;
            const glm::vec3 da = axes[pl.A];
            const glm::vec3 db = axes[pl.B];
            pl.Visible =
                ProjectWorldToScreen(vp, imgMin, imgSize, worldPos + da * p0 + db * p0, pl.Quad[0]) &&
                ProjectWorldToScreen(vp, imgMin, imgSize, worldPos + da * p1 + db * p0, pl.Quad[1]) &&
                ProjectWorldToScreen(vp, imgMin, imgSize, worldPos + da * p1 + db * p1, pl.Quad[2]) &&
                ProjectWorldToScreen(vp, imgMin, imgSize, worldPos + da * p0 + db * p1, pl.Quad[3]);
        }
    }

} // namespace

    void DrawTranslateGizmo(ImDrawList* dl,
                            const ImVec2& imgMin,
                            const ImVec2& imgMax,
                            const PerspectiveCamera& cam,
                            const glm::vec3& worldPos,
                            const glm::quat& worldRot,
                            const std::array<glm::vec3, 3>& axes,
                            float worldRadius,
                            const StudioGizmoParams& params,
                            StudioGizmoState& state,
                            StudioGizmoResult& result) {
        const ImVec2 imgSize(std::max(1.0f, imgMax.x - imgMin.x), std::max(1.0f, imgMax.y - imgMin.y));
        const glm::mat4 vp = cam.GetViewProjectionMatrix();
        const ImVec2 mousePos = ImGui::GetIO().MousePos;
        const bool mouseInside = (mousePos.x >= imgMin.x && mousePos.x <= imgMax.x &&
                                  mousePos.y >= imgMin.y && mousePos.y <= imgMax.y);
        const glm::vec3 camPos = cam.GetPosition();
        const glm::vec3 toCam = glm::normalize(camPos - worldPos);
        ImVec2 pivotScr;
        if (!ProjectWorldToScreen(vp, imgMin, imgSize, worldPos, pivotScr)) return;

        std::array<PlaneDef, 3> planes = {{
            { 0, 1, 2, StudioGizmoHandle::TranslateXY },
            { 1, 2, 0, StudioGizmoHandle::TranslateYZ },
            { 0, 2, 1, StudioGizmoHandle::TranslateXZ }
        }};
        BuildPlanarQuads(vp, imgMin, imgSize, worldPos, axes, toCam, worldRadius * 0.24f, worldRadius * 0.44f, planes);

        std::array<ImVec2, 3> shaftTips{}, coneTips{};
        std::array<bool, 3> axisValid{};
        std::array<float, 3> axisDepth{};
        const float shaftLen = worldRadius * 0.84f;
        const float coneLen = worldRadius * 0.24f;
        const float coneRad = worldRadius * 0.068f;
        for (int ai = 0; ai < 3; ++ai) {
            axisValid[ai] = ProjectWorldToScreen(vp, imgMin, imgSize, worldPos + axes[ai] * shaftLen, shaftTips[ai]) &&
                            ProjectWorldToScreen(vp, imgMin, imgSize, worldPos + axes[ai] * (shaftLen + coneLen), coneTips[ai]);
            axisDepth[ai] = glm::length(camPos - (worldPos + axes[ai] * (worldRadius * 0.5f)));
        }

        if (!IsTranslateHandle(state.Active)) {
            state.Hovered = StudioGizmoHandle::None;
            if (params.AllowInput && mouseInside) {
                for (const auto& pl : planes) {
                    if (pl.Visible && PointInConvexQuad(mousePos, pl.Quad)) {
                        state.Hovered = pl.Handle;
                        break;
                    }
                }
                if (state.Hovered == StudioGizmoHandle::None) {
                    float bestDist = kAxisPickRadiusPx;
                    for (int ai = 0; ai < 3; ++ai) {
                        if (!axisValid[ai]) continue;
                        const float d = DistancePointToSegmentPx(mousePos, pivotScr, coneTips[ai]);
                        if (d <= bestDist) {
                            bestDist = d;
                            state.Hovered = TranslateAxisHandle(ai);
                        }
                    }
                }
            }
            if (state.Hovered != StudioGizmoHandle::None && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                state.Active = state.Hovered;
                state.DragStartPos = worldPos;
                state.DragStartRot = glm::normalize(worldRot);
                state.DragDeltaWorld = glm::vec3(0.0f);
                const int ai = HandleAxisIndex(state.Hovered);
                if (ai >= 0) {
                    state.DragAxisDir = axes[ai];
                    const glm::vec3 side = glm::cross(state.DragAxisDir, toCam);
                    state.DragPlaneNormal = (glm::length(side) > 1e-4f)
                        ? glm::normalize(glm::cross(side, state.DragAxisDir))
                        : axes[(ai + 1) % 3];
                } else {
                    for (const auto& pl : planes) {
                        if (pl.Handle == state.Hovered) {
                            state.DragPlaneNormal = axes[pl.N];
                            state.DragPlaneU = axes[pl.A];
                            state.DragPlaneV = axes[pl.B];
                            break;
                        }
                    }
                }
                glm::vec3 rayO(0.0f), rayD(0.0f, 0.0f, -1.0f);
                if (!ComputeStudioGizmoRay(cam, imgMin, imgMax, mousePos, rayO, rayD) ||
                    !IntersectRayPlane(rayO, rayD, worldPos, state.DragPlaneNormal, state.DragStartHitWorld)) {
                    state.Active = StudioGizmoHandle::None;
                }
            }
        }

        if (IsTranslateHandle(state.Active)) {
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                state.Active = StudioGizmoHandle::None;
            } else {
                glm::vec3 rayO(0.0f), rayD(0.0f, 0.0f, -1.0f), hit(0.0f);
                if (ComputeStudioGizmoRay(cam, imgMin, imgMax, mousePos, rayO, rayD) &&
                    IntersectRayPlane(rayO, rayD, state.DragStartPos, state.DragPlaneNormal, hit)) {
                    const glm::vec3 rawDelta = hit - state.DragStartHitWorld;
                    const int ai = HandleAxisIndex(state.Active);
                    if (ai >= 0) {
                        float proj = glm::dot(rawDelta, state.DragAxisDir);
                        if (params.SnapEnabled) proj = SnapStudioGizmoScalar(proj, params.TranslateSnapStep);
                        state.DragDeltaWorld = state.DragAxisDir * proj;
                    } else {
                        float du = glm::dot(rawDelta, state.DragPlaneU);
                        float dv = glm::dot(rawDelta, state.DragPlaneV);
                        if (params.SnapEnabled) {
                            du = SnapStudioGizmoScalar(du, params.TranslateSnapStep);
                            dv = SnapStudioGizmoScalar(dv, params.TranslateSnapStep);
                        }
                        state.DragDeltaWorld = state.DragPlaneU * du + state.DragPlaneV * dv;
                    }
                    result.NewWorldPos = state.DragStartPos + state.DragDeltaWorld;
                    result.NewWorldRot = state.DragStartRot;
                    result.Changed = true;
                }
            }
        }

        const bool draggingNow = IsTranslateHandle(state.Active);
        if (draggingNow) {
            const int activeAi = HandleAxisIndex(state.Active);
            if (activeAi >= 0) {
                ImVec2 ga, gb;
                const float span = worldRadius * 3.5f;
                if (ProjectWorldToScreen(vp, imgMin, imgSize, state.DragStartPos - state.DragAxisDir * span, ga) &&
                    ProjectWorldToScreen(vp, imgMin, imgSize, state.DragStartPos + state.DragAxisDir * span, gb)) {
                    dl->AddLine(ga, gb, EditorTheme::ToU32(AxisBaseColor(activeAi), 0.45f), 1.2f);
                }
            }
        }

        for (const auto& pl : planes) {
            if (!pl.Visible) continue;
            const bool isActive = (state.Active == pl.Handle);
            const bool isHov = (!draggingNow && state.Hovered == pl.Handle);
            const ImVec4 col = (isActive || isHov) ? EditorTheme::AccentPrimaryHover : AxisBaseColor(pl.N);
            dl->AddQuadFilled(pl.Quad[0], pl.Quad[1], pl.Quad[2], pl.Quad[3],
                              EditorTheme::ToU32(col, (isActive || isHov) ? 0.52f : (draggingNow ? 0.08f : 0.22f)));
            dl->AddQuad(pl.Quad[0], pl.Quad[1], pl.Quad[2], pl.Quad[3],
                        EditorTheme::ToU32(col, (isActive || isHov) ? 0.96f : (draggingNow ? 0.20f : 0.72f)), 1.2f);
        }

        std::array<int, 3> order = { 0, 1, 2 };
        std::sort(order.begin(), order.end(), [&](int a, int b) { return axisDepth[a] > axisDepth[b]; });
        for (int ai : order) {
            if (!axisValid[ai]) continue;
            const StudioGizmoHandle ah = TranslateAxisHandle(ai);
            const bool isActive = (state.Active == ah);
            const bool isHov = (!draggingNow && state.Hovered == ah);
            const float alpha = (draggingNow && !isActive) ? 0.25f : 0.98f;
            const ImVec4 col = (isActive || isHov) ? EditorTheme::AccentPrimaryHover : AxisBaseColor(ai);
            const float thick = (isActive || isHov) ? 3.8f : 2.8f;
            dl->AddLine(pivotScr, shaftTips[ai], EditorTheme::ToU32(EditorTheme::BgVoid, 0.78f * alpha), thick + 2.2f);
            dl->AddLine(pivotScr, shaftTips[ai], EditorTheme::ToU32(col, alpha), thick);
            DrawShadedConeArrowhead(dl, vp, imgMin, imgSize, worldPos + axes[ai] * shaftLen, axes[ai],
                                    axes[(ai + 1) % 3], axes[(ai + 2) % 3], camPos, coneLen, coneRad, col, alpha);
        }

        dl->AddCircleFilled(pivotScr, 5.5f, EditorTheme::ToU32(EditorTheme::BgVoid, 0.85f));
        dl->AddCircleFilled(pivotScr, 4.0f, EditorTheme::ToU32(EditorTheme::TextPrimary, 0.95f));

        if (draggingNow) {
            char readout[64];
            const int activeAi = HandleAxisIndex(state.Active);
            if (activeAi >= 0) {
                std::snprintf(readout, sizeof(readout), "%s  %+.3fm", AxisLabel(activeAi), glm::dot(state.DragDeltaWorld, state.DragAxisDir));
            } else {
                std::snprintf(readout, sizeof(readout), "d %.3f, %.3fm",
                              glm::dot(state.DragDeltaWorld, state.DragPlaneU),
                              glm::dot(state.DragDeltaWorld, state.DragPlaneV));
            }
            DrawReadoutBadge(dl, mousePos, imgMin, imgMax, readout);
        }
    }

    void DrawScaleGizmo(ImDrawList* dl,
                        const ImVec2& imgMin,
                        const ImVec2& imgMax,
                        const PerspectiveCamera& cam,
                        const glm::vec3& worldPos,
                        const glm::quat& worldRot,
                        const std::array<glm::vec3, 3>& axes,
                        float worldRadius,
                        const StudioGizmoParams& params,
                        StudioGizmoState& state,
                        StudioGizmoResult& result) {
        const ImVec2 imgSize(std::max(1.0f, imgMax.x - imgMin.x), std::max(1.0f, imgMax.y - imgMin.y));
        const glm::mat4 vp = cam.GetViewProjectionMatrix();
        const ImVec2 mousePos = ImGui::GetIO().MousePos;
        const bool mouseInside = (mousePos.x >= imgMin.x && mousePos.x <= imgMax.x &&
                                  mousePos.y >= imgMin.y && mousePos.y <= imgMax.y);
        const glm::vec3 camPos = cam.GetPosition();
        const glm::vec3 toCam = glm::normalize(camPos - worldPos);
        ImVec2 pivotScr;
        if (!ProjectWorldToScreen(vp, imgMin, imgSize, worldPos, pivotScr)) return;

        std::array<PlaneDef, 3> planes = {{
            { 0, 1, 2, StudioGizmoHandle::ScaleXY },
            { 1, 2, 0, StudioGizmoHandle::ScaleYZ },
            { 0, 2, 1, StudioGizmoHandle::ScaleXZ }
        }};
        BuildPlanarQuads(vp, imgMin, imgSize, worldPos, axes, toCam, worldRadius * 0.24f, worldRadius * 0.44f, planes);

        const bool draggingNowBefore = IsScaleHandle(state.Active);
        std::array<glm::vec3, 3> tipWorlds{};
        std::array<ImVec2, 3> tipScrs{};
        std::array<bool, 3> axisValid{};
        std::array<float, 3> axisDepth{};
        const float baseShaftLen = worldRadius * 0.88f;
        const float cubeHalf = worldRadius * 0.068f;
        for (int ai = 0; ai < 3; ++ai) {
            float visualFactor = 1.0f;
            if (draggingNowBefore) {
                visualFactor = std::clamp(state.DragCurrentScaleFactor[ai], 0.35f, 2.2f);
            }
            tipWorlds[ai] = worldPos + axes[ai] * (baseShaftLen * visualFactor);
            axisValid[ai] = ProjectWorldToScreen(vp, imgMin, imgSize, tipWorlds[ai], tipScrs[ai]);
            axisDepth[ai] = glm::length(camPos - (worldPos + axes[ai] * (worldRadius * 0.5f)));
        }

        if (!draggingNowBefore) {
            state.Hovered = StudioGizmoHandle::None;
            if (params.AllowInput && mouseInside) {
                const float centerDx = mousePos.x - pivotScr.x;
                const float centerDy = mousePos.y - pivotScr.y;
                if ((centerDx * centerDx + centerDy * centerDy) <= (kCenterCubePickPx * kCenterCubePickPx)) {
                    state.Hovered = StudioGizmoHandle::ScaleXYZ;
                }
                if (state.Hovered == StudioGizmoHandle::None) {
                    for (const auto& pl : planes) {
                        if (pl.Visible && PointInConvexQuad(mousePos, pl.Quad)) {
                            state.Hovered = pl.Handle;
                            break;
                        }
                    }
                }
                if (state.Hovered == StudioGizmoHandle::None) {
                    float bestDist = kAxisPickRadiusPx;
                    for (int ai = 0; ai < 3; ++ai) {
                        if (!axisValid[ai]) continue;
                        const float d = DistancePointToSegmentPx(mousePos, pivotScr, tipScrs[ai]);
                        if (d <= bestDist) {
                            bestDist = d;
                            state.Hovered = ScaleAxisHandle(ai);
                        }
                    }
                }
            }
            if (state.Hovered != StudioGizmoHandle::None && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                state.Active = state.Hovered;
                state.DragStartPos = worldPos;
                state.DragStartRot = glm::normalize(worldRot);
                state.DragStartScale = glm::max(glm::vec3(0.001f), params.CurrentScale);
                state.DragCurrentScaleFactor = glm::vec3(1.0f);
                state.DragStartMouse = mousePos;
                state.DragWorldRadius = worldRadius;

                if (state.Hovered != StudioGizmoHandle::ScaleXYZ) {
                    const int ai = HandleAxisIndex(state.Hovered);
                    if (ai >= 0) {
                        state.DragAxisDir = axes[ai];
                        const glm::vec3 side = glm::cross(state.DragAxisDir, toCam);
                        state.DragPlaneNormal = (glm::length(side) > 1e-4f)
                            ? glm::normalize(glm::cross(side, state.DragAxisDir))
                            : axes[(ai + 1) % 3];
                    } else {
                        for (const auto& pl : planes) {
                            if (pl.Handle == state.Hovered) {
                                state.DragPlaneNormal = axes[pl.N];
                                state.DragPlaneU = axes[pl.A];
                                state.DragPlaneV = axes[pl.B];
                                break;
                            }
                        }
                    }
                    glm::vec3 rayO(0.0f), rayD(0.0f, 0.0f, -1.0f);
                    if (!ComputeStudioGizmoRay(cam, imgMin, imgMax, mousePos, rayO, rayD) ||
                        !IntersectRayPlane(rayO, rayD, worldPos, state.DragPlaneNormal, state.DragStartHitWorld)) {
                        state.Active = StudioGizmoHandle::None;
                    }
                }
            }
        }

        if (IsScaleHandle(state.Active)) {
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                state.Active = StudioGizmoHandle::None;
            } else {
                auto snapFactor = [&](float rawFactor, float startAxisVal) {
                    if (!params.SnapEnabled || params.ScaleSnapStep <= 1e-6f) return std::max(0.01f, rawFactor);
                    const float target = SnapStudioGizmoScalar(startAxisVal * rawFactor, params.ScaleSnapStep);
                    return std::max(0.01f, target / std::max(0.001f, startAxisVal));
                };

                glm::vec3 factor(1.0f);
                if (state.Active == StudioGizmoHandle::ScaleXYZ) {
                    const float deltaPx = (mousePos.x - state.DragStartMouse.x) - (mousePos.y - state.DragStartMouse.y);
                    const float rawF = std::max(0.01f, 1.0f + deltaPx / 90.0f);
                    const float snapped = snapFactor(rawF, state.DragStartScale.x);
                    factor = glm::vec3(snapped);
                } else {
                    glm::vec3 rayO(0.0f), rayD(0.0f, 0.0f, -1.0f), hit(0.0f);
                    if (ComputeStudioGizmoRay(cam, imgMin, imgMax, mousePos, rayO, rayD) &&
                        IntersectRayPlane(rayO, rayD, state.DragStartPos, state.DragPlaneNormal, hit)) {
                        const glm::vec3 rawDelta = hit - state.DragStartHitWorld;
                        const float denom = std::max(0.02f, state.DragWorldRadius * 0.88f);
                        const int ai = HandleAxisIndex(state.Active);
                        if (ai >= 0) {
                            const float rawF = std::max(0.01f, 1.0f + glm::dot(rawDelta, state.DragAxisDir) / denom);
                            factor[ai] = snapFactor(rawF, state.DragStartScale[ai]);
                        } else {
                            int pa = 0, pb = 1;
                            for (const auto& pl : planes) {
                                if (pl.Handle == state.Active) { pa = pl.A; pb = pl.B; break; }
                            }
                            const float fu = std::max(0.01f, 1.0f + glm::dot(rawDelta, state.DragPlaneU) / denom);
                            const float fv = std::max(0.01f, 1.0f + glm::dot(rawDelta, state.DragPlaneV) / denom);
                            factor[pa] = snapFactor(fu, state.DragStartScale[pa]);
                            factor[pb] = snapFactor(fv, state.DragStartScale[pb]);
                        }
                    }
                }
                state.DragCurrentScaleFactor = factor;
                result.NewWorldPos = state.DragStartPos;
                result.NewWorldRot = state.DragStartRot;
                result.NewScale = glm::max(glm::vec3(0.001f), state.DragStartScale * factor);
                result.Changed = true;
            }
        }

        const bool draggingNow = IsScaleHandle(state.Active);
        for (const auto& pl : planes) {
            if (!pl.Visible) continue;
            const bool isActive = (state.Active == pl.Handle);
            const bool isHov = (!draggingNow && state.Hovered == pl.Handle);
            const ImVec4 col = (isActive || isHov) ? EditorTheme::AccentPrimaryHover : AxisBaseColor(pl.N);
            dl->AddQuadFilled(pl.Quad[0], pl.Quad[1], pl.Quad[2], pl.Quad[3],
                              EditorTheme::ToU32(col, (isActive || isHov) ? 0.52f : (draggingNow ? 0.08f : 0.22f)));
            dl->AddQuad(pl.Quad[0], pl.Quad[1], pl.Quad[2], pl.Quad[3],
                        EditorTheme::ToU32(col, (isActive || isHov) ? 0.96f : (draggingNow ? 0.20f : 0.72f)), 1.2f);
        }

        std::array<int, 3> order = { 0, 1, 2 };
        std::sort(order.begin(), order.end(), [&](int a, int b) { return axisDepth[a] > axisDepth[b]; });
        for (int ai : order) {
            if (!axisValid[ai]) continue;
            const StudioGizmoHandle sh = ScaleAxisHandle(ai);
            const bool isActive = (state.Active == sh || state.Active == StudioGizmoHandle::ScaleXYZ);
            const bool isHov = (!draggingNow && (state.Hovered == sh || state.Hovered == StudioGizmoHandle::ScaleXYZ));
            const float alpha = (draggingNow && !isActive) ? 0.25f : 0.98f;
            const ImVec4 col = (isActive || isHov) ? EditorTheme::AccentPrimaryHover : AxisBaseColor(ai);
            const float thick = (isActive || isHov) ? 3.8f : 2.8f;
            dl->AddLine(pivotScr, tipScrs[ai], EditorTheme::ToU32(EditorTheme::BgVoid, 0.78f * alpha), thick + 2.2f);
            dl->AddLine(pivotScr, tipScrs[ai], EditorTheme::ToU32(col, alpha), thick);
            DrawShadedCubeHandle(dl, vp, imgMin, imgSize, tipWorlds[ai], axes, camPos, cubeHalf, col, alpha);
        }

        const bool centerActive = (state.Active == StudioGizmoHandle::ScaleXYZ);
        const bool centerHov = (!draggingNow && state.Hovered == StudioGizmoHandle::ScaleXYZ);
        DrawShadedCubeHandle(dl, vp, imgMin, imgSize, worldPos, axes, camPos, worldRadius * 0.085f,
                             (centerActive || centerHov) ? EditorTheme::AccentPrimaryHover : EditorTheme::TextPrimary, 0.98f);

        if (draggingNow) {
            char readout[64];
            if (state.Active == StudioGizmoHandle::ScaleXYZ) {
                std::snprintf(readout, sizeof(readout), "XYZ  %.2fx", state.DragCurrentScaleFactor.x);
            } else {
                const int ai = HandleAxisIndex(state.Active);
                if (ai >= 0) {
                    std::snprintf(readout, sizeof(readout), "%s  %.2fx", AxisLabel(ai), state.DragCurrentScaleFactor[ai]);
                } else {
                    int pa = 0, pb = 1;
                    for (const auto& pl : planes) {
                        if (pl.Handle == state.Active) { pa = pl.A; pb = pl.B; break; }
                    }
                    std::snprintf(readout, sizeof(readout), "%s%s  %.2fx, %.2fx",
                                  AxisLabel(pa), AxisLabel(pb),
                                  state.DragCurrentScaleFactor[pa], state.DragCurrentScaleFactor[pb]);
                }
            }
            DrawReadoutBadge(dl, mousePos, imgMin, imgMax, readout);
        }
    }

} // namespace Kite::StudioGizmoInternal
