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

#include <Kite/StudioTransformGizmo.hpp>
#include <array>

namespace Kite::StudioGizmoInternal {

    inline constexpr float kAxisPickRadiusPx = 10.0f;
    inline constexpr float kArcPickRadiusPx = 11.5f;
    inline constexpr float kCenterCubePickPx = 11.0f;

    ImVec4 ScaleRgb(const ImVec4& c, float scale, float alphaScale = 1.0f);
    ImVec4 AxisBaseColor(int axisIdx);
    const char* AxisLabel(int axisIdx) noexcept;
    int HandleAxisIndex(StudioGizmoHandle h) noexcept;
    bool IsRotateHandle(StudioGizmoHandle h) noexcept;
    bool IsTranslateHandle(StudioGizmoHandle h) noexcept;
    bool IsScaleHandle(StudioGizmoHandle h) noexcept;
    StudioGizmoHandle TranslateAxisHandle(int axisIdx) noexcept;
    StudioGizmoHandle RotateAxisHandle(int axisIdx) noexcept;
    StudioGizmoHandle ScaleAxisHandle(int axisIdx) noexcept;

    bool ProjectWorldToScreen(const glm::mat4& vp,
                              const ImVec2& imgMin,
                              const ImVec2& imgSize,
                              const glm::vec3& worldPt,
                              ImVec2& outScreen,
                              float* outDepth = nullptr);
    float DistancePointToSegmentPx(const ImVec2& p, const ImVec2& a, const ImVec2& b);
    bool PointInConvexQuad(const ImVec2& p, const std::array<ImVec2, 4>& q);
    bool IntersectRayPlane(const glm::vec3& rayOrig,
                           const glm::vec3& rayDir,
                           const glm::vec3& planePt,
                           const glm::vec3& planeNorm,
                           glm::vec3& outHit);
    void DrawReadoutBadge(ImDrawList* dl,
                          const ImVec2& anchor,
                          const ImVec2& imgMin,
                          const ImVec2& imgMax,
                          const char* text);
    void DrawShadedConeArrowhead(ImDrawList* dl,
                                 const glm::mat4& vp,
                                 const ImVec2& imgMin,
                                 const ImVec2& imgSize,
                                 const glm::vec3& basePt,
                                 const glm::vec3& axisDir,
                                 const glm::vec3& orthoU,
                                 const glm::vec3& orthoV,
                                 const glm::vec3& camPos,
                                 float coneLen,
                                 float coneRadius,
                                 const ImVec4& baseCol,
                                 float alphaScale);
    void DrawShadedCubeHandle(ImDrawList* dl,
                              const glm::mat4& vp,
                              const ImVec2& imgMin,
                              const ImVec2& imgSize,
                              const glm::vec3& centerPt,
                              const std::array<glm::vec3, 3>& axes,
                              const glm::vec3& camPos,
                              float halfExtent,
                              const ImVec4& baseCol,
                              float alphaScale);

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
                            StudioGizmoResult& result);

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
                        StudioGizmoResult& result);

} // namespace Kite::StudioGizmoInternal
