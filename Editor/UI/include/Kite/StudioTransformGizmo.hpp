#pragma once

#include <Kite/PerspectiveCamera.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <imgui.h>
#include <cstdint>

namespace Kite {

    enum class StudioGizmoOp : uint8_t {
        Translate = 0,
        Rotate = 1,
        Scale = 2
    };

    enum class StudioGizmoSpace : uint8_t {
        Local = 0,
        World = 1
    };

    enum class StudioGizmoHandle : uint8_t {
        None = 0,
        TranslateX,
        TranslateY,
        TranslateZ,
        TranslateXY,
        TranslateYZ,
        TranslateXZ,
        RotateX,
        RotateY,
        RotateZ,
        ScaleX,
        ScaleY,
        ScaleZ,
        ScaleXY,
        ScaleYZ,
        ScaleXZ,
        ScaleXYZ
    };

    struct StudioGizmoState {
        StudioGizmoHandle Hovered = StudioGizmoHandle::None;
        StudioGizmoHandle Active = StudioGizmoHandle::None;

        glm::vec3 DragStartPos{ 0.0f };
        glm::quat DragStartRot{ 1.0f, 0.0f, 0.0f, 0.0f };
        glm::vec3 DragStartScale{ 1.0f };
        glm::vec3 DragCurrentScaleFactor{ 1.0f };
        glm::vec3 DragStartHitWorld{ 0.0f };
        glm::vec3 DragAxisDir{ 1.0f, 0.0f, 0.0f };
        glm::vec3 DragPlaneNormal{ 0.0f, 1.0f, 0.0f };
        glm::vec3 DragPlaneU{ 1.0f, 0.0f, 0.0f };
        glm::vec3 DragPlaneV{ 0.0f, 0.0f, 1.0f };

        glm::vec3 DragStartRadial{ 1.0f, 0.0f, 0.0f };
        glm::vec3 DragStartTangent{ 0.0f, 0.0f, 1.0f };
        float DragPrevAngleRad = 0.0f;
        float DragAngleRad = 0.0f;
        float DragSnappedAngleRad = 0.0f;
        glm::vec3 DragDeltaWorld{ 0.0f };

        bool DragUseScreenFallback = false;
        ImVec2 DragScreenPivot{ 0.0f, 0.0f };
        ImVec2 DragScreenTangent{ 1.0f, 0.0f };
        ImVec2 DragStartMouse{ 0.0f, 0.0f };
        float DragWorldRadius = 0.25f;
    };

    struct StudioGizmoParams {
        StudioGizmoOp Operation = StudioGizmoOp::Rotate;
        StudioGizmoSpace Space = StudioGizmoSpace::Local;
        bool SnapEnabled = false;
        float TranslateSnapStep = 0.05f;
        float RotateSnapDegrees = 15.0f;
        float ScaleSnapStep = 0.1f;
        glm::vec3 CurrentScale{ 1.0f };
        float ScreenRadiusPx = 76.0f;
        bool AllowInput = true;
    };

    struct StudioGizmoResult {
        bool Changed = false;
        bool Hovered = false;
        bool Using = false;
        glm::vec3 NewWorldPos{ 0.0f };
        glm::quat NewWorldRot{ 1.0f, 0.0f, 0.0f, 0.0f };
        glm::vec3 NewScale{ 1.0f };
    };

    /**
     * @brief Computes a normalized world-space picking ray from viewport screen coordinates.
     */
    bool ComputeStudioGizmoRay(const PerspectiveCamera& cam,
                               const ImVec2& imgMin,
                               const ImVec2& imgMax,
                               const ImVec2& mousePos,
                               glm::vec3& outOrigin,
                               glm::vec3& outDir);

    /**
     * @brief Snaps a scalar angle or distance to the nearest multiple of @p step.
     */
    float SnapStudioGizmoScalar(float value, float step) noexcept;

    /**
     * @brief Renders and handles interaction for a UE5-style 3D transform gizmo (quarter-arc
     *        rotate with protractor ticks, filled sector wedge, and degree readout; shaded
     *        3D cone arrows and planar quads for translate) using EditorTheme tokens exclusively.
     */
    StudioGizmoResult ManipulateStudioTransformGizmo(ImDrawList* dl,
                                                     const ImVec2& imgMin,
                                                     const ImVec2& imgMax,
                                                     const PerspectiveCamera& cam,
                                                     const glm::vec3& worldPos,
                                                     const glm::quat& worldRot,
                                                     const StudioGizmoParams& params,
                                                     StudioGizmoState& state);

} // namespace Kite
