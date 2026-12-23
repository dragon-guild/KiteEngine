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
#include <Kite/ImGuiLayer.hpp>

#include <glm/gtc/constants.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

namespace Kite {
namespace StudioGizmoInternal {

    namespace {
        constexpr float kTwoPi = glm::two_pi<float>();
        constexpr float kHalfPi = glm::half_pi<float>();
    }

    ImVec4 ScaleRgb(const ImVec4& c, float scale, float alphaScale) {
        return ImVec4{
            std::clamp(c.x * scale, 0.0f, 1.0f),
            std::clamp(c.y * scale, 0.0f, 1.0f),
            std::clamp(c.z * scale, 0.0f, 1.0f),
            std::clamp(c.w * alphaScale, 0.0f, 1.0f)
        };
    }

    ImVec4 AxisBaseColor(int axisIdx) {
        if (axisIdx == 0) return EditorTheme::AxisX;
        if (axisIdx == 1) return EditorTheme::AxisY;
        return EditorTheme::AxisZ;
    }

    const char* AxisLabel(int axisIdx) noexcept {
        if (axisIdx == 0) return "X";
        if (axisIdx == 1) return "Y";
        return "Z";
    }

    int HandleAxisIndex(StudioGizmoHandle h) noexcept {
        switch (h) {
            case StudioGizmoHandle::TranslateX:
            case StudioGizmoHandle::RotateX:
            case StudioGizmoHandle::ScaleX: return 0;
            case StudioGizmoHandle::TranslateY:
            case StudioGizmoHandle::RotateY:
            case StudioGizmoHandle::ScaleY: return 1;
            case StudioGizmoHandle::TranslateZ:
            case StudioGizmoHandle::RotateZ:
            case StudioGizmoHandle::ScaleZ: return 2;
            default: return -1;
        }
    }

    bool IsRotateHandle(StudioGizmoHandle h) noexcept {
        return h == StudioGizmoHandle::RotateX || h == StudioGizmoHandle::RotateY || h == StudioGizmoHandle::RotateZ;
    }

    bool IsTranslateHandle(StudioGizmoHandle h) noexcept {
        return h == StudioGizmoHandle::TranslateX || h == StudioGizmoHandle::TranslateY || h == StudioGizmoHandle::TranslateZ ||
               h == StudioGizmoHandle::TranslateXY || h == StudioGizmoHandle::TranslateYZ || h == StudioGizmoHandle::TranslateXZ;
    }

    bool IsScaleHandle(StudioGizmoHandle h) noexcept {
        return h == StudioGizmoHandle::ScaleX || h == StudioGizmoHandle::ScaleY || h == StudioGizmoHandle::ScaleZ ||
               h == StudioGizmoHandle::ScaleXY || h == StudioGizmoHandle::ScaleYZ || h == StudioGizmoHandle::ScaleXZ ||
               h == StudioGizmoHandle::ScaleXYZ;
    }

    StudioGizmoHandle TranslateAxisHandle(int axisIdx) noexcept {
        return axisIdx == 0 ? StudioGizmoHandle::TranslateX : (axisIdx == 1 ? StudioGizmoHandle::TranslateY : StudioGizmoHandle::TranslateZ);
    }

    StudioGizmoHandle RotateAxisHandle(int axisIdx) noexcept {
        return axisIdx == 0 ? StudioGizmoHandle::RotateX : (axisIdx == 1 ? StudioGizmoHandle::RotateY : StudioGizmoHandle::RotateZ);
    }

    StudioGizmoHandle ScaleAxisHandle(int axisIdx) noexcept {
        return axisIdx == 0 ? StudioGizmoHandle::ScaleX : (axisIdx == 1 ? StudioGizmoHandle::ScaleY : StudioGizmoHandle::ScaleZ);
    }

    bool ProjectWorldToScreen(const glm::mat4& vp, const ImVec2& imgMin, const ImVec2& imgSize,
                              const glm::vec3& worldPt, ImVec2& outScreen, float* outDepth) {
        const glm::vec4 clip = vp * glm::vec4(worldPt, 1.0f);
        if (clip.w <= 1e-5f) return false;
        const glm::vec3 ndc = glm::vec3(clip) / clip.w;
        outScreen.x = imgMin.x + (ndc.x * 0.5f + 0.5f) * imgSize.x;
        outScreen.y = imgMin.y + (0.5f - ndc.y * 0.5f) * imgSize.y;
        if (outDepth) *outDepth = ndc.z;
        return true;
    }

    float DistancePointToSegmentPx(const ImVec2& p, const ImVec2& a, const ImVec2& b) {
        const float abx = b.x - a.x;
        const float aby = b.y - a.y;
        const float lenSq = abx * abx + aby * aby;
        if (lenSq <= 1e-6f) {
            return std::sqrt((p.x - a.x) * (p.x - a.x) + (p.y - a.y) * (p.y - a.y));
        }
        const float t = std::clamp(((p.x - a.x) * abx + (p.y - a.y) * aby) / lenSq, 0.0f, 1.0f);
        const float dx = p.x - (a.x + abx * t);
        const float dy = p.y - (a.y + aby * t);
        return std::sqrt(dx * dx + dy * dy);
    }

    bool PointInConvexQuad(const ImVec2& p, const std::array<ImVec2, 4>& q) {
        float sign = 0.0f;
        for (size_t i = 0; i < 4; ++i) {
            const ImVec2& a = q[i];
            const ImVec2& b = q[(i + 1) % 4];
            const float cross = (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
            if (std::abs(cross) < 1e-4f) continue;
            if (sign == 0.0f) sign = cross;
            else if ((sign > 0.0f) != (cross > 0.0f)) return false;
        }
        return sign != 0.0f;
    }

    bool IntersectRayPlane(const glm::vec3& rayOrig, const glm::vec3& rayDir,
                           const glm::vec3& planePt, const glm::vec3& planeNorm, glm::vec3& outHit) {
        const float denom = glm::dot(rayDir, planeNorm);
        if (std::abs(denom) < 1e-5f) return false;
        const float t = glm::dot(planePt - rayOrig, planeNorm) / denom;
        if (t < 0.0f) return false;
        outHit = rayOrig + rayDir * t;
        return true;
    }

    void DrawReadoutBadge(ImDrawList* dl, const ImVec2& anchor, const ImVec2& imgMin,
                          const ImVec2& imgMax, const char* text) {
        if (!dl || !text || !*text) return;
        ImFont* boldFont = ImGuiLayer::GetBoldFont() ? ImGuiLayer::GetBoldFont() : ImGui::GetFont();
        const float fontSize = ImGui::GetFontSize() * 0.90f;
        const ImVec2 tSz = boldFont->CalcTextSizeA(fontSize, FLT_MAX, -1.0f, text);
        const float w = tSz.x + 16.0f;
        const float h = tSz.y + 8.0f;
        const float x = std::clamp(anchor.x + 12.0f, imgMin.x + 6.0f, std::max(imgMin.x + 6.0f, imgMax.x - w - 6.0f));
        const float y = std::clamp(anchor.y - h * 0.5f, imgMin.y + 6.0f, std::max(imgMin.y + 6.0f, imgMax.y - h - 6.0f));
        dl->AddRectFilled(ImVec2(x, y), ImVec2(x + w, y + h), EditorTheme::ToU32(EditorTheme::BgFloatingHud), 4.0f);
        dl->AddRect(ImVec2(x, y), ImVec2(x + w, y + h), EditorTheme::ToU32(EditorTheme::AccentPrimary, 0.85f), 4.0f, 0, 1.0f);
        dl->AddText(boldFont, fontSize, ImVec2(x + 8.0f, y + 4.0f), EditorTheme::ToU32(EditorTheme::TextPrimary), text);
    }

    void DrawShadedConeArrowhead(ImDrawList* dl, const glm::mat4& vp, const ImVec2& imgMin, const ImVec2& imgSize,
                                 const glm::vec3& basePt, const glm::vec3& axisDir,
                                 const glm::vec3& orthoU, const glm::vec3& orthoV,
                                 const glm::vec3& camPos, float coneLen, float coneRadius,
                                 const ImVec4& baseCol, float alphaScale) {
        constexpr int kSegs = 8;
        const glm::vec3 tipPt = basePt + axisDir * coneLen;
        ImVec2 tipScr;
        if (!ProjectWorldToScreen(vp, imgMin, imgSize, tipPt, tipScr)) return;

        std::array<glm::vec3, kSegs> ringW{};
        std::array<ImVec2, kSegs> ringS{};
        for (int i = 0; i < kSegs; ++i) {
            const float a = (kTwoPi * static_cast<float>(i)) / static_cast<float>(kSegs);
            ringW[i] = basePt + (orthoU * std::cos(a) + orthoV * std::sin(a)) * coneRadius;
            if (!ProjectWorldToScreen(vp, imgMin, imgSize, ringW[i], ringS[i])) return;
        }
        const glm::vec3 lightDir = glm::normalize(camPos - tipPt);
        const ImU32 outlineCol = EditorTheme::ToU32(EditorTheme::BgVoid, 0.72f * alphaScale);
        struct Face { int Index; float Depth; float Shade; };
        std::array<Face, kSegs> faces{};
        for (int i = 0; i < kSegs; ++i) {
            const int j = (i + 1) % kSegs;
            const glm::vec3 mid = (ringW[i] + ringW[j] + tipPt) * (1.0f / 3.0f);
            const glm::vec3 n = glm::normalize(glm::cross(ringW[j] - ringW[i], tipPt - ringW[i]));
            faces[i] = { i, glm::length(camPos - mid), 0.58f + 0.42f * std::abs(glm::dot(n, lightDir)) };
        }
        std::sort(faces.begin(), faces.end(), [](const Face& a, const Face& b) { return a.Depth > b.Depth; });

        // Disable AA fill during sharp cone wedge fills to prevent ImGui miter spikes at the apex.
        const ImDrawListFlags prevFlags = dl->Flags;
        dl->Flags &= ~ImDrawListFlags_AntiAliasedFill;
        for (const auto& f : faces) {
            const int j = (f.Index + 1) % kSegs;
            dl->AddTriangleFilled(ringS[f.Index], ringS[j], tipScr, EditorTheme::ToU32(ScaleRgb(baseCol, f.Shade, alphaScale)));
        }
        dl->Flags = prevFlags;

        // Clean AA outer silhouette: 2 extremal side edges to apex + base rim.
        ImVec2 baseScr;
        if (ProjectWorldToScreen(vp, imgMin, imgSize, basePt, baseScr)) {
            const float ax = tipScr.x - baseScr.x;
            const float ay = tipScr.y - baseScr.y;
            const float len = std::sqrt(ax * ax + ay * ay);
            if (len > 1e-3f) {
                const float px = -ay / len;
                const float py = ax / len;
                int minIdx = 0;
                int maxIdx = 0;
                float minProj = 1e9f;
                float maxProj = -1e9f;
                for (int i = 0; i < kSegs; ++i) {
                    const float proj = (ringS[i].x - baseScr.x) * px + (ringS[i].y - baseScr.y) * py;
                    if (proj < minProj) { minProj = proj; minIdx = i; }
                    if (proj > maxProj) { maxProj = proj; maxIdx = i; }
                }
                dl->AddLine(ringS[minIdx], tipScr, outlineCol, 1.0f);
                dl->AddLine(ringS[maxIdx], tipScr, outlineCol, 1.0f);
            }
        }
        dl->AddPolyline(ringS.data(), kSegs, outlineCol, ImDrawFlags_Closed, 0.9f);
    }

    void DrawShadedCubeHandle(ImDrawList* dl, const glm::mat4& vp, const ImVec2& imgMin, const ImVec2& imgSize,
                              const glm::vec3& centerPt, const std::array<glm::vec3, 3>& axes,
                              const glm::vec3& camPos, float halfExtent, const ImVec4& baseCol, float alphaScale) {
        const glm::vec3 ax = axes[0] * halfExtent;
        const glm::vec3 ay = axes[1] * halfExtent;
        const glm::vec3 az = axes[2] * halfExtent;
        const std::array<glm::vec3, 8> cornersW = {{
            centerPt - ax - ay - az, centerPt + ax - ay - az, centerPt + ax + ay - az, centerPt - ax + ay - az,
            centerPt - ax - ay + az, centerPt + ax - ay + az, centerPt + ax + ay + az, centerPt - ax + ay + az
        }};
        std::array<ImVec2, 8> cornersS{};
        for (size_t i = 0; i < 8; ++i) {
            if (!ProjectWorldToScreen(vp, imgMin, imgSize, cornersW[i], cornersS[i])) return;
        }
        static constexpr int kFaces[6][4] = {
            {0, 1, 2, 3}, {4, 5, 6, 7}, {0, 1, 5, 4},
            {2, 3, 7, 6}, {0, 3, 7, 4}, {1, 2, 6, 5}
        };
        const glm::vec3 lightDir = glm::normalize(camPos - centerPt);
        struct Face { int Idx; float Depth; float Shade; };
        std::array<Face, 6> faces{};
        for (int fi = 0; fi < 6; ++fi) {
            const auto& q = kFaces[fi];
            const glm::vec3 mid = (cornersW[q[0]] + cornersW[q[1]] + cornersW[q[2]] + cornersW[q[3]]) * 0.25f;
            const glm::vec3 n = glm::normalize(mid - centerPt);
            faces[fi] = { fi, glm::length(camPos - mid), 0.56f + 0.44f * std::max(0.0f, glm::dot(n, lightDir)) };
        }
        std::sort(faces.begin(), faces.end(), [](const Face& a, const Face& b) { return a.Depth > b.Depth; });
        const ImU32 rimCol = EditorTheme::ToU32(EditorTheme::BgVoid, 0.72f * alphaScale);
        for (const auto& f : faces) {
            const auto& q = kFaces[f.Idx];
            dl->AddQuadFilled(cornersS[q[0]], cornersS[q[1]], cornersS[q[2]], cornersS[q[3]],
                              EditorTheme::ToU32(ScaleRgb(baseCol, f.Shade, alphaScale)));
            dl->AddQuad(cornersS[q[0]], cornersS[q[1]], cornersS[q[2]], cornersS[q[3]], rimCol, 0.8f);
        }
    }

} // namespace StudioGizmoInternal

namespace {
    using namespace StudioGizmoInternal;

    constexpr float kTwoPi = glm::two_pi<float>();
    constexpr float kHalfPi = glm::half_pi<float>();

    float UnwrapAngleDelta(float prevRad, float currRad) {
        float d = currRad - prevRad;
        while (d > glm::pi<float>()) d -= kTwoPi;
        while (d < -glm::pi<float>()) d += kTwoPi;
        return d;
    }

    void ComputeAxisBasis(const glm::quat& worldRot, StudioGizmoSpace space, std::array<glm::vec3, 3>& outAxes) {
        const glm::quat q = (space == StudioGizmoSpace::Local) ? glm::normalize(worldRot) : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        outAxes[0] = glm::normalize(q * glm::vec3(1.0f, 0.0f, 0.0f));
        outAxes[1] = glm::normalize(q * glm::vec3(0.0f, 1.0f, 0.0f));
        outAxes[2] = glm::normalize(q * glm::vec3(0.0f, 0.0f, 1.0f));
    }

    float ComputeWorldRadius(const PerspectiveCamera& cam, const glm::vec3& worldPos, float imgHeight, float screenRadiusPx) {
        const float dist = std::max(0.05f, glm::length(cam.GetPosition() - worldPos));
        const float projY = std::max(0.1f, cam.GetProjectionMatrix()[1][1]);
        return std::max(0.02f, ((2.0f * dist) / (projY * std::max(1.0f, imgHeight))) * screenRadiusPx);
    }

    void DrawRotateGizmo(ImDrawList* dl, const ImVec2& imgMin, const ImVec2& imgMax,
                         const PerspectiveCamera& cam, const glm::vec3& worldPos, const glm::quat& worldRot,
                         const std::array<glm::vec3, 3>& axes, float worldRadius,
                         const StudioGizmoParams& params, StudioGizmoState& state, StudioGizmoResult& result) {
        const ImVec2 imgSize(std::max(1.0f, imgMax.x - imgMin.x), std::max(1.0f, imgMax.y - imgMin.y));
        const glm::mat4 vp = cam.GetViewProjectionMatrix();
        const ImVec2 mousePos = ImGui::GetIO().MousePos;
        const bool mouseInside = (mousePos.x >= imgMin.x && mousePos.x <= imgMax.x &&
                                  mousePos.y >= imgMin.y && mousePos.y <= imgMax.y);
        const glm::vec3 toCam = glm::normalize(cam.GetPosition() - worldPos);
        ImVec2 pivotScr;
        if (!ProjectWorldToScreen(vp, imgMin, imgSize, worldPos, pivotScr)) return;

        struct ArcGeom { glm::vec3 U; glm::vec3 V; std::array<ImVec2, 25> Pts{}; bool Valid = false; float DistPx = 1e9f; };
        std::array<ArcGeom, 3> arcs{};
        constexpr int kArcSteps = 24;
        for (int ai = 0; ai < 3; ++ai) {
            const glm::vec3 uBase = axes[(ai + 1) % 3];
            const glm::vec3 vBase = axes[(ai + 2) % 3];
            arcs[ai].U = uBase * ((glm::dot(toCam, uBase) >= 0.0f) ? 1.0f : -1.0f);
            arcs[ai].V = vBase * ((glm::dot(toCam, vBase) >= 0.0f) ? 1.0f : -1.0f);
            arcs[ai].Valid = true;
            for (int s = 0; s <= kArcSteps; ++s) {
                const float theta = kHalfPi * (static_cast<float>(s) / static_cast<float>(kArcSteps));
                const glm::vec3 pt = worldPos + (arcs[ai].U * std::cos(theta) + arcs[ai].V * std::sin(theta)) * worldRadius;
                if (!ProjectWorldToScreen(vp, imgMin, imgSize, pt, arcs[ai].Pts[s])) { arcs[ai].Valid = false; break; }
            }
            if (arcs[ai].Valid) {
                for (int s = 0; s < kArcSteps; ++s) {
                    arcs[ai].DistPx = std::min(arcs[ai].DistPx, DistancePointToSegmentPx(mousePos, arcs[ai].Pts[s], arcs[ai].Pts[s + 1]));
                }
            }
        }

        if (!IsRotateHandle(state.Active)) {
            state.Hovered = StudioGizmoHandle::None;
            if (params.AllowInput && mouseInside) {
                float bestDist = kArcPickRadiusPx;
                for (int ai = 0; ai < 3; ++ai) {
                    if (arcs[ai].Valid && arcs[ai].DistPx <= bestDist) {
                        bestDist = arcs[ai].DistPx;
                        state.Hovered = RotateAxisHandle(ai);
                    }
                }
            }
            if (state.Hovered != StudioGizmoHandle::None && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                const int ai = HandleAxisIndex(state.Hovered);
                state.Active = state.Hovered;
                state.DragStartPos = worldPos;
                state.DragStartRot = glm::normalize(worldRot);
                state.DragAxisDir = axes[ai];
                state.DragPlaneNormal = axes[ai];
                state.DragPlaneU = glm::normalize(axes[(ai + 1) % 3]);
                state.DragPlaneV = glm::normalize(axes[(ai + 2) % 3]);
                state.DragStartMouse = mousePos;
                state.DragWorldRadius = worldRadius;
                state.DragAngleRad = state.DragSnappedAngleRad = state.DragPrevAngleRad = 0.0f;
                state.DragScreenPivot = pivotScr;
                state.DragUseScreenFallback = false;

                glm::vec3 rayO(0.0f), rayD(0.0f, 0.0f, -1.0f), hit(0.0f);
                if (ComputeStudioGizmoRay(cam, imgMin, imgMax, mousePos, rayO, rayD) &&
                    std::abs(glm::dot(rayD, state.DragAxisDir)) >= 0.14f &&
                    IntersectRayPlane(rayO, rayD, worldPos, state.DragAxisDir, hit) &&
                    glm::length(hit - worldPos) > 1e-4f) {
                    state.DragStartRadial = glm::normalize(hit - worldPos);
                    state.DragStartTangent = glm::normalize(glm::cross(state.DragAxisDir, state.DragStartRadial));
                    state.DragPrevAngleRad = std::atan2(glm::dot(state.DragStartRadial, state.DragPlaneV),
                                                        glm::dot(state.DragStartRadial, state.DragPlaneU));
                } else {
                    state.DragUseScreenFallback = true;
                    const glm::vec3 midDir = glm::normalize(arcs[ai].U + arcs[ai].V);
                    state.DragStartRadial = midDir;
                    state.DragStartTangent = glm::normalize(glm::cross(state.DragAxisDir, midDir));
                    ImVec2 tipS;
                    if (ProjectWorldToScreen(vp, imgMin, imgSize, worldPos + (midDir + state.DragStartTangent * 0.25f) * worldRadius, tipS) &&
                        ProjectWorldToScreen(vp, imgMin, imgSize, worldPos + midDir * worldRadius, state.DragScreenPivot)) {
                        const float tx = tipS.x - state.DragScreenPivot.x;
                        const float ty = tipS.y - state.DragScreenPivot.y;
                        const float tl = std::sqrt(tx * tx + ty * ty);
                        state.DragScreenTangent = (tl > 1e-3f) ? ImVec2(tx / tl, ty / tl) : ImVec2(1.0f, 0.0f);
                    } else {
                        state.DragScreenTangent = ImVec2(1.0f, 0.0f);
                    }
                }
            }
        }

        if (IsRotateHandle(state.Active)) {
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                state.Active = StudioGizmoHandle::None;
            } else {
                if (state.DragUseScreenFallback) {
                    const float projPx = (mousePos.x - state.DragStartMouse.x) * state.DragScreenTangent.x +
                                         (mousePos.y - state.DragStartMouse.y) * state.DragScreenTangent.y;
                    state.DragAngleRad = projPx / std::max(28.0f, params.ScreenRadiusPx);
                } else {
                    glm::vec3 rayO(0.0f), rayD(0.0f, 0.0f, -1.0f), hit(0.0f);
                    if (ComputeStudioGizmoRay(cam, imgMin, imgMax, mousePos, rayO, rayD) &&
                        IntersectRayPlane(rayO, rayD, state.DragStartPos, state.DragAxisDir, hit) &&
                        glm::length(hit - state.DragStartPos) > 1e-4f) {
                        const glm::vec3 rNorm = glm::normalize(hit - state.DragStartPos);
                        const float curAngle = std::atan2(glm::dot(rNorm, state.DragPlaneV), glm::dot(rNorm, state.DragPlaneU));
                        state.DragAngleRad += UnwrapAngleDelta(state.DragPrevAngleRad, curAngle);
                        state.DragPrevAngleRad = curAngle;
                    }
                }
                float angleDeg = glm::degrees(state.DragAngleRad);
                if (params.SnapEnabled) angleDeg = SnapStudioGizmoScalar(angleDeg, params.RotateSnapDegrees);
                state.DragSnappedAngleRad = glm::radians(angleDeg);
                result.NewWorldPos = state.DragStartPos;
                result.NewWorldRot = glm::normalize(glm::angleAxis(state.DragSnappedAngleRad, state.DragAxisDir) * state.DragStartRot);
                result.Changed = true;
            }
        }

        const bool draggingNow = IsRotateHandle(state.Active);
        const int activeAxis = HandleAxisIndex(state.Active);
        for (int ai = 0; ai < 3; ++ai) {
            if (!arcs[ai].Valid || (draggingNow && ai == activeAxis)) continue;
            const bool isHov = (!draggingNow && HandleAxisIndex(state.Hovered) == ai);
            const float alpha = draggingNow ? 0.22f : 0.96f;
            const ImVec4 col = isHov ? EditorTheme::AccentPrimaryHover : AxisBaseColor(ai);
            const float thick = isHov ? 5.2f : 3.8f;
            dl->AddPolyline(arcs[ai].Pts.data(), kArcSteps + 1, EditorTheme::ToU32(EditorTheme::BgVoid, 0.85f * alpha), ImDrawFlags_None, thick + 2.4f);
            dl->AddPolyline(arcs[ai].Pts.data(), kArcSteps + 1, EditorTheme::ToU32(col, alpha), ImDrawFlags_None, thick);
            ImVec2 c0a, c0b, c1a, c1b;
            if (ProjectWorldToScreen(vp, imgMin, imgSize, worldPos + arcs[ai].U * (worldRadius * 0.90f), c0a) &&
                ProjectWorldToScreen(vp, imgMin, imgSize, worldPos + arcs[ai].U * (worldRadius * 1.07f), c0b)) {
                dl->AddLine(c0a, c0b, EditorTheme::ToU32(col, alpha), 2.2f);
            }
            if (ProjectWorldToScreen(vp, imgMin, imgSize, worldPos + arcs[ai].V * (worldRadius * 0.90f), c1a) &&
                ProjectWorldToScreen(vp, imgMin, imgSize, worldPos + arcs[ai].V * (worldRadius * 1.07f), c1b)) {
                dl->AddLine(c1a, c1b, EditorTheme::ToU32(col, alpha), 2.2f);
            }
        }

        if (draggingNow && activeAxis >= 0) {
            constexpr int kRingSegs = 72;
            const float r = state.DragWorldRadius;
            std::array<ImVec2, kRingSegs + 1> ringPts{};
            bool ringValid = true;
            for (int i = 0; i <= kRingSegs; ++i) {
                const float a = (kTwoPi * static_cast<float>(i)) / static_cast<float>(kRingSegs);
                const glm::vec3 pt = state.DragStartPos + (state.DragStartRadial * std::cos(a) + state.DragStartTangent * std::sin(a)) * r;
                if (!ProjectWorldToScreen(vp, imgMin, imgSize, pt, ringPts[i])) { ringValid = false; break; }
            }
            if (ringValid) {
                const float visualSweep = std::clamp(state.DragSnappedAngleRad, -kTwoPi, kTwoPi);
                const int wedgeSegs = std::max(1, static_cast<int>(std::ceil(std::abs(visualSweep) / glm::radians(5.0f))));
                for (int s = 0; s < wedgeSegs; ++s) {
                    const float a0 = visualSweep * (static_cast<float>(s) / static_cast<float>(wedgeSegs));
                    const float a1 = visualSweep * (static_cast<float>(s + 1) / static_cast<float>(wedgeSegs));
                    ImVec2 p0s, p1s;
                    if (ProjectWorldToScreen(vp, imgMin, imgSize, state.DragStartPos + (state.DragStartRadial * std::cos(a0) + state.DragStartTangent * std::sin(a0)) * r, p0s) &&
                        ProjectWorldToScreen(vp, imgMin, imgSize, state.DragStartPos + (state.DragStartRadial * std::cos(a1) + state.DragStartTangent * std::sin(a1)) * r, p1s)) {
                        dl->AddTriangleFilled(pivotScr, p0s, p1s, EditorTheme::ToU32(EditorTheme::AccentPrimary, 0.24f));
                    }
                }
                dl->AddPolyline(ringPts.data(), kRingSegs + 1, EditorTheme::ToU32(EditorTheme::BgVoid, 0.85f), ImDrawFlags_None, 4.6f);
                dl->AddPolyline(ringPts.data(), kRingSegs + 1, EditorTheme::ToU32(EditorTheme::AccentPrimaryHover, 0.96f), ImDrawFlags_None, 2.4f);
                for (int deg = 0; deg < 360; deg += 5) {
                    const bool major = (deg % 45 == 0);
                    const bool med = (deg % 15 == 0);
                    const float innerFrac = major ? 0.80f : (med ? 0.87f : 0.93f);
                    const float a = glm::radians(static_cast<float>(deg));
                    const glm::vec3 dir = state.DragStartRadial * std::cos(a) + state.DragStartTangent * std::sin(a);
                    ImVec2 ta, tb;
                    if (ProjectWorldToScreen(vp, imgMin, imgSize, state.DragStartPos + dir * (r * innerFrac), ta) &&
                        ProjectWorldToScreen(vp, imgMin, imgSize, state.DragStartPos + dir * r, tb)) {
                        dl->AddLine(ta, tb, EditorTheme::ToU32(major ? EditorTheme::TextPrimary : EditorTheme::TextSecondary, major ? 0.85f : (med ? 0.62f : 0.34f)), major ? 1.5f : 1.0f);
                    }
                }
                ImVec2 startTip, curTip;
                const glm::vec3 curDir = state.DragStartRadial * std::cos(state.DragSnappedAngleRad) + state.DragStartTangent * std::sin(state.DragSnappedAngleRad);
                if (ProjectWorldToScreen(vp, imgMin, imgSize, state.DragStartPos + state.DragStartRadial * r, startTip)) {
                    dl->AddLine(pivotScr, startTip, EditorTheme::ToU32(EditorTheme::TextSecondary, 0.72f), 1.4f);
                }
                if (ProjectWorldToScreen(vp, imgMin, imgSize, state.DragStartPos + curDir * r, curTip)) {
                    dl->AddLine(pivotScr, curTip, EditorTheme::ToU32(EditorTheme::AccentPrimaryHover, 0.98f), 2.2f);
                    dl->AddCircleFilled(curTip, 4.0f, EditorTheme::ToU32(EditorTheme::AccentPrimaryHover));
                    char readout[48];
                    std::snprintf(readout, sizeof(readout), "%s  %+.1f deg", AxisLabel(activeAxis), glm::degrees(state.DragSnappedAngleRad));
                    DrawReadoutBadge(dl, curTip, imgMin, imgMax, readout);
                }
            }
        }
        dl->AddCircleFilled(pivotScr, 4.5f, EditorTheme::ToU32(EditorTheme::BgVoid, 0.85f));
        dl->AddCircleFilled(pivotScr, 3.2f, EditorTheme::ToU32(EditorTheme::TextPrimary, 0.92f));
    }

} // namespace

    bool ComputeStudioGizmoRay(const PerspectiveCamera& cam, const ImVec2& imgMin, const ImVec2& imgMax,
                               const ImVec2& mousePos, glm::vec3& outOrigin, glm::vec3& outDir) {
        const float w = imgMax.x - imgMin.x;
        const float h = imgMax.y - imgMin.y;
        if (w <= 1.0f || h <= 1.0f) return false;
        const float ndcX = ((mousePos.x - imgMin.x) / w) * 2.0f - 1.0f;
        const float ndcY = 1.0f - ((mousePos.y - imgMin.y) / h) * 2.0f;
        const glm::mat4 invVP = glm::inverse(cam.GetViewProjectionMatrix());
        glm::vec4 nearW = invVP * glm::vec4(ndcX, ndcY, -1.0f, 1.0f);
        glm::vec4 farW = invVP * glm::vec4(ndcX, ndcY, 1.0f, 1.0f);
        if (std::abs(nearW.w) < 1e-6f || std::abs(farW.w) < 1e-6f) return false;
        nearW /= nearW.w;
        farW /= farW.w;
        const glm::vec3 diff = glm::vec3(farW - nearW);
        const float len = glm::length(diff);
        if (len < 1e-6f) return false;
        outOrigin = glm::vec3(nearW);
        outDir = diff / len;
        return true;
    }

    float SnapStudioGizmoScalar(float value, float step) noexcept {
        if (!std::isfinite(value) || !std::isfinite(step) || step <= 1e-6f) return value;
        return std::round(value / step) * step;
    }

    StudioGizmoResult ManipulateStudioTransformGizmo(ImDrawList* dl, const ImVec2& imgMin, const ImVec2& imgMax,
                                                     const PerspectiveCamera& cam, const glm::vec3& worldPos,
                                                     const glm::quat& worldRot, const StudioGizmoParams& params,
                                                     StudioGizmoState& state) {
        StudioGizmoResult result;
        result.NewWorldPos = worldPos;
        result.NewWorldRot = glm::normalize(worldRot);
        result.NewScale = params.CurrentScale;
        if (!dl || (imgMax.x - imgMin.x) <= 2.0f || (imgMax.y - imgMin.y) <= 2.0f) {
            state.Hovered = StudioGizmoHandle::None;
            state.Active = StudioGizmoHandle::None;
            return result;
        }
        if ((params.Operation == StudioGizmoOp::Rotate && !IsRotateHandle(state.Active)) ||
            (params.Operation == StudioGizmoOp::Translate && !IsTranslateHandle(state.Active)) ||
            (params.Operation == StudioGizmoOp::Scale && !IsScaleHandle(state.Active))) {
            state.Active = StudioGizmoHandle::None;
        }

        const StudioGizmoSpace effSpace = (params.Operation == StudioGizmoOp::Scale) ? StudioGizmoSpace::Local : params.Space;
        std::array<glm::vec3, 3> axes{};
        ComputeAxisBasis(worldRot, effSpace, axes);
        const float worldRadius = ComputeWorldRadius(cam, worldPos, imgMax.y - imgMin.y, params.ScreenRadiusPx);

        if (params.Operation == StudioGizmoOp::Rotate) {
            DrawRotateGizmo(dl, imgMin, imgMax, cam, worldPos, worldRot, axes, worldRadius, params, state, result);
        } else if (params.Operation == StudioGizmoOp::Scale) {
            DrawScaleGizmo(dl, imgMin, imgMax, cam, worldPos, worldRot, axes, worldRadius, params, state, result);
        } else {
            DrawTranslateGizmo(dl, imgMin, imgMax, cam, worldPos, worldRot, axes, worldRadius, params, state, result);
        }

        result.Using = (state.Active != StudioGizmoHandle::None);
        result.Hovered = result.Using || (state.Hovered != StudioGizmoHandle::None);
        return result;
    }

} // namespace Kite
