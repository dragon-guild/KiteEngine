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
#include <Kite/PluginSDK.hpp>
#include <cstdint>
#include <string>
#include <vector>

#if defined(_WIN32)
#define MODULE_IMPORT extern "C" __declspec(dllimport)
#else
#define MODULE_IMPORT extern "C"
#endif

// Core Spline C-ABI imports from SplineRuntime
MODULE_IMPORT float* kite_spline_width(void*) noexcept;
MODULE_IMPORT float* kite_spline_step(void*) noexcept;
MODULE_IMPORT void kite_spline_notify_modified(void*) noexcept;
MODULE_IMPORT void kite_spline_notify_modified_preview(void*, bool) noexcept;
MODULE_IMPORT std::uint32_t kite_spline_get_point_count(void*) noexcept;
MODULE_IMPORT bool kite_spline_get_point(void*, std::uint32_t, float*, float*, float*, float*, float*) noexcept;
MODULE_IMPORT bool kite_spline_set_point(void*, std::uint32_t, const float*, const float*, const float*, float, float) noexcept;
MODULE_IMPORT bool kite_spline_insert_point(void*, std::uint32_t, const float*) noexcept;
MODULE_IMPORT bool kite_spline_remove_point(void*, std::uint32_t) noexcept;
MODULE_IMPORT std::uint32_t kite_spline_get_point_tangent_mode(const void*, std::uint32_t) noexcept;
MODULE_IMPORT bool kite_spline_set_point_tangent_mode(void*, std::uint32_t, std::uint32_t) noexcept;
MODULE_IMPORT bool kite_spline_set_point_tangent_handle(void*, std::uint32_t, bool, const float*) noexcept;
MODULE_IMPORT float kite_spline_get_point_height_scale(const void*, std::uint32_t) noexcept;
MODULE_IMPORT bool kite_spline_set_point_height_scale(void*, std::uint32_t, float) noexcept;
MODULE_IMPORT float kite_spline_get_point_custom_attr(const void*, std::uint32_t, std::uint32_t) noexcept;
MODULE_IMPORT bool kite_spline_set_point_custom_attr(void*, std::uint32_t, std::uint32_t, float) noexcept;
MODULE_IMPORT bool kite_spline_split_at_distance(void*, float, std::uint32_t*) noexcept;
MODULE_IMPORT void kite_spline_reverse(void*) noexcept;
MODULE_IMPORT bool kite_spline_resample(void*, float) noexcept;
MODULE_IMPORT bool kite_spline_simplify(void*, float) noexcept;
MODULE_IMPORT bool kite_spline_smooth(void*, std::uint32_t, float) noexcept;
MODULE_IMPORT std::uint32_t kite_spline_sample_curve_polyline(void*, std::uint32_t, float*, float*, float*, float*) noexcept;
MODULE_IMPORT bool kite_spline_closest_local_distance(void*, const float*, float*, float*) noexcept;
MODULE_IMPORT std::uint32_t kite_spline_get_mode(void*) noexcept;
MODULE_IMPORT void kite_spline_set_mode(void*, std::uint32_t) noexcept;
MODULE_IMPORT bool kite_spline_get_closed(void*) noexcept;
MODULE_IMPORT void kite_spline_set_closed(void*, bool) noexcept;
MODULE_IMPORT std::uint32_t kite_spline_get_profile(void*) noexcept;
MODULE_IMPORT void kite_spline_set_profile(void*, std::uint32_t) noexcept;
MODULE_IMPORT std::uint32_t kite_spline_get_deformer_mesh(void*, char*, std::uint32_t) noexcept;
MODULE_IMPORT void kite_spline_set_deformer_mesh(void*, const char*) noexcept;
MODULE_IMPORT std::uint32_t kite_spline_get_material(const void*, char*, std::uint32_t) noexcept;
MODULE_IMPORT void kite_spline_set_material(void*, const char*) noexcept;
MODULE_IMPORT std::uint32_t kite_spline_get_material_slot_count(const void*) noexcept;
MODULE_IMPORT std::uint32_t kite_spline_get_material_slot(const void*, std::uint32_t, char*, std::uint32_t) noexcept;
MODULE_IMPORT bool kite_spline_set_material_slot(void*, std::uint32_t, const char*) noexcept;
MODULE_IMPORT bool kite_spline_add_material_slot(void*, const char*) noexcept;
MODULE_IMPORT bool kite_spline_remove_material_slot(void*, std::uint32_t) noexcept;
MODULE_IMPORT std::uint32_t kite_spline_get_custom_profile_count(const void*) noexcept;
MODULE_IMPORT bool kite_spline_get_custom_profile_vertex(const void*, std::uint32_t, float*, float*, float*, std::uint32_t*) noexcept;
MODULE_IMPORT bool kite_spline_set_custom_profile_vertex(void*, std::uint32_t, float, float, float, std::uint32_t) noexcept;
MODULE_IMPORT bool kite_spline_add_custom_profile_vertex(void*, float, float, float, std::uint32_t) noexcept;
MODULE_IMPORT bool kite_spline_remove_custom_profile_vertex(void*, std::uint32_t) noexcept;
MODULE_IMPORT float* kite_spline_uv_tile_ptr(void*) noexcept;
MODULE_IMPORT float* kite_spline_curvature_tol_ptr(void*) noexcept;
MODULE_IMPORT float* kite_spline_tension_ptr(void*) noexcept;
MODULE_IMPORT float* kite_spline_chunk_length_ptr(void*) noexcept;
MODULE_IMPORT float* kite_spline_crease_angle_ptr(void*) noexcept;
MODULE_IMPORT float* kite_spline_deformer_spacing_ptr(void*) noexcept;
MODULE_IMPORT std::uint32_t kite_spline_get_bool_flags(const void*) noexcept;
MODULE_IMPORT void kite_spline_set_bool_flags(void*, std::uint32_t) noexcept;
MODULE_IMPORT std::uint32_t kite_spline_get_forward_axis(const void*) noexcept;
MODULE_IMPORT void kite_spline_set_forward_axis(void*, std::uint32_t) noexcept;
MODULE_IMPORT std::uint32_t kite_spline_get_deformer_axis(const void*) noexcept;
MODULE_IMPORT void kite_spline_set_deformer_axis(void*, std::uint32_t) noexcept;
MODULE_IMPORT std::uint32_t kite_spline_serialize_snapshot(void*, char*, std::uint32_t) noexcept;
MODULE_IMPORT bool kite_spline_apply_snapshot(void*, const char*, std::uint32_t) noexcept;

// SplineFollower imports
MODULE_IMPORT std::uint64_t kite_follower_get_target_uuid(const void*) noexcept;
MODULE_IMPORT void kite_follower_set_target_uuid(void*, std::uint64_t) noexcept;
MODULE_IMPORT float* kite_follower_speed_ptr(void*) noexcept;
MODULE_IMPORT float* kite_follower_distance_ptr(void*) noexcept;
MODULE_IMPORT float* kite_follower_lateral_ptr(void*) noexcept;
MODULE_IMPORT float* kite_follower_vertical_ptr(void*) noexcept;
MODULE_IMPORT std::uint32_t kite_follower_get_loop_mode(const void*) noexcept;
MODULE_IMPORT void kite_follower_set_loop_mode(void*, std::uint32_t) noexcept;
MODULE_IMPORT std::uint32_t kite_follower_get_flags(const void*) noexcept;
MODULE_IMPORT void kite_follower_set_flags(void*, std::uint32_t) noexcept;
MODULE_IMPORT float* kite_follower_duration_ptr(void*) noexcept;
MODULE_IMPORT float* kite_follower_progress_ptr(void*) noexcept;
MODULE_IMPORT std::uint32_t kite_follower_get_ease_mode(const void*) noexcept;
MODULE_IMPORT void kite_follower_set_ease_mode(void*, std::uint32_t) noexcept;
MODULE_IMPORT std::uint32_t kite_follower_get_forward_axis(const void*) noexcept;
MODULE_IMPORT void kite_follower_set_forward_axis(void*, std::uint32_t) noexcept;
MODULE_IMPORT bool kite_follower_apply_preview(void*, std::uint64_t, std::uint64_t) noexcept;

// Junction imports
MODULE_IMPORT std::uint8_t kite_junction_get_topology(const void*) noexcept;
MODULE_IMPORT bool kite_junction_set_topology(void*, std::uint8_t) noexcept;
MODULE_IMPORT float* kite_junction_fillet_ptr(void*) noexcept;
MODULE_IMPORT float* kite_junction_island_ptr(void*) noexcept;
MODULE_IMPORT float* kite_junction_default_width_ptr(void*) noexcept;
MODULE_IMPORT void kite_junction_rebuild_now(void*) noexcept;
MODULE_IMPORT std::uint32_t kite_junction_get_material(const void*, char*, std::uint32_t) noexcept;
MODULE_IMPORT void kite_junction_set_material(void*, const char*) noexcept;
MODULE_IMPORT std::uint32_t kite_junction_get_surface_tag(const void*, char*, std::uint32_t) noexcept;
MODULE_IMPORT void kite_junction_set_surface_tag(void*, const char*) noexcept;
MODULE_IMPORT std::uint32_t kite_junction_get_flags(const void*) noexcept;
MODULE_IMPORT void kite_junction_set_flags(void*, std::uint32_t) noexcept;
MODULE_IMPORT std::uint32_t kite_junction_get_arm_count(const void*) noexcept;
MODULE_IMPORT bool kite_junction_get_arm(const void*, std::uint32_t, std::uint64_t*, std::uint8_t*, float*, float*, float*, std::uint8_t*) noexcept;
MODULE_IMPORT bool kite_junction_set_arm(void*, std::uint32_t, std::uint64_t, std::uint8_t, float, float, float, std::uint8_t) noexcept;
MODULE_IMPORT bool kite_junction_add_arm(void*, std::uint64_t, std::uint8_t, float, float, float) noexcept;
MODULE_IMPORT bool kite_junction_remove_arm(void*, std::uint32_t) noexcept;
MODULE_IMPORT bool kite_junction_snap_connected_arms(void*) noexcept;
MODULE_IMPORT std::uint32_t kite_junction_serialize_snapshot(void*, char*, std::uint32_t) noexcept;
MODULE_IMPORT bool kite_junction_apply_snapshot(void*, const char*, std::uint32_t) noexcept;

// WaterRibbon imports
MODULE_IMPORT void kite_water_rebuild_now(void*) noexcept;
MODULE_IMPORT float* kite_water_width_ptr(void*) noexcept;
MODULE_IMPORT float* kite_water_depth_ptr(void*) noexcept;
MODULE_IMPORT float* kite_water_flow_speed_ptr(void*) noexcept;
MODULE_IMPORT float* kite_water_buoyancy_ptr(void*) noexcept;
MODULE_IMPORT float* kite_water_drag_ptr(void*) noexcept;
MODULE_IMPORT std::uint64_t kite_water_get_target_uuid(const void*) noexcept;
MODULE_IMPORT void kite_water_set_target_uuid(void*, std::uint64_t) noexcept;
MODULE_IMPORT float* kite_water_shoreline_ptr(void*) noexcept;
MODULE_IMPORT float* kite_water_surface_offset_ptr(void*) noexcept;
MODULE_IMPORT std::uint32_t kite_water_get_material(const void*, char*, std::uint32_t) noexcept;
MODULE_IMPORT void kite_water_set_material(void*, const char*) noexcept;
MODULE_IMPORT std::uint32_t kite_water_get_surface_tag(const void*, char*, std::uint32_t) noexcept;
MODULE_IMPORT void kite_water_set_surface_tag(void*, const char*) noexcept;
MODULE_IMPORT std::uint32_t kite_water_get_flags(const void*) noexcept;
MODULE_IMPORT void kite_water_set_flags(void*, std::uint32_t) noexcept;

// SplineExtrude imports
MODULE_IMPORT std::uint64_t kite_extrude_get_target_uuid(const void*) noexcept;
MODULE_IMPORT void kite_extrude_set_target_uuid(void*, std::uint64_t) noexcept;
MODULE_IMPORT std::uint32_t kite_extrude_get_profile(const void*) noexcept;
MODULE_IMPORT void kite_extrude_set_profile(void*, std::uint32_t) noexcept;
MODULE_IMPORT float* kite_extrude_width_override_ptr(void*) noexcept;
MODULE_IMPORT float* kite_extrude_step_override_ptr(void*) noexcept;
MODULE_IMPORT float* kite_extrude_uv_tile_ptr(void*) noexcept;
MODULE_IMPORT float* kite_extrude_curvature_tol_ptr(void*) noexcept;
MODULE_IMPORT float* kite_extrude_chunk_length_ptr(void*) noexcept;
MODULE_IMPORT float* kite_extrude_crease_angle_ptr(void*) noexcept;
MODULE_IMPORT std::uint32_t kite_extrude_get_flags(const void*) noexcept;
MODULE_IMPORT void kite_extrude_set_flags(void*, std::uint32_t) noexcept;
MODULE_IMPORT std::uint32_t kite_extrude_get_material(const void*, char*, std::uint32_t) noexcept;
MODULE_IMPORT void kite_extrude_set_material(void*, const char*) noexcept;
MODULE_IMPORT std::uint32_t kite_extrude_get_material_slot_count(const void*) noexcept;
MODULE_IMPORT std::uint32_t kite_extrude_get_material_slot(const void*, std::uint32_t, char*, std::uint32_t) noexcept;
MODULE_IMPORT bool kite_extrude_set_material_slot(void*, std::uint32_t, const char*) noexcept;
MODULE_IMPORT bool kite_extrude_add_material_slot(void*, const char*) noexcept;
MODULE_IMPORT bool kite_extrude_remove_material_slot(void*, std::uint32_t) noexcept;
MODULE_IMPORT std::uint32_t kite_extrude_get_custom_profile_count(const void*) noexcept;
MODULE_IMPORT bool kite_extrude_get_custom_profile_vertex(const void*, std::uint32_t, float*, float*, float*, std::uint32_t*) noexcept;
MODULE_IMPORT bool kite_extrude_set_custom_profile_vertex(void*, std::uint32_t, float, float, float, std::uint32_t) noexcept;
MODULE_IMPORT bool kite_extrude_add_custom_profile_vertex(void*, float, float, float, std::uint32_t) noexcept;
MODULE_IMPORT bool kite_extrude_remove_custom_profile_vertex(void*, std::uint32_t) noexcept;
MODULE_IMPORT std::uint32_t kite_extrude_get_render_proxy_count(const void*) noexcept;
MODULE_IMPORT void kite_extrude_rebuild_now(void*) noexcept;

// SplineMeshDeformer imports
MODULE_IMPORT std::uint64_t kite_deformer_get_target_uuid(const void*) noexcept;
MODULE_IMPORT void kite_deformer_set_target_uuid(void*, std::uint64_t) noexcept;
MODULE_IMPORT std::uint32_t kite_deformer_get_mesh(const void*, char*, std::uint32_t) noexcept;
MODULE_IMPORT void kite_deformer_set_mesh(void*, const char*) noexcept;
MODULE_IMPORT std::uint32_t kite_deformer_get_material(const void*, char*, std::uint32_t) noexcept;
MODULE_IMPORT void kite_deformer_set_material(void*, const char*) noexcept;
MODULE_IMPORT std::uint32_t kite_deformer_get_start_cap_mesh(const void*, char*, std::uint32_t) noexcept;
MODULE_IMPORT void kite_deformer_set_start_cap_mesh(void*, const char*) noexcept;
MODULE_IMPORT std::uint32_t kite_deformer_get_end_cap_mesh(const void*, char*, std::uint32_t) noexcept;
MODULE_IMPORT void kite_deformer_set_end_cap_mesh(void*, const char*) noexcept;
MODULE_IMPORT std::uint32_t kite_deformer_get_axis(const void*) noexcept;
MODULE_IMPORT void kite_deformer_set_axis(void*, std::uint32_t) noexcept;
MODULE_IMPORT float* kite_deformer_spacing_ptr(void*) noexcept;
MODULE_IMPORT float* kite_deformer_lateral_ptr(void*) noexcept;
MODULE_IMPORT float* kite_deformer_vertical_ptr(void*) noexcept;
MODULE_IMPORT float* kite_deformer_range_start_ptr(void*) noexcept;
MODULE_IMPORT float* kite_deformer_range_end_ptr(void*) noexcept;
MODULE_IMPORT float* kite_deformer_chunk_length_ptr(void*) noexcept;
MODULE_IMPORT std::uint32_t kite_deformer_get_flags(const void*) noexcept;
MODULE_IMPORT void kite_deformer_set_flags(void*, std::uint32_t) noexcept;
MODULE_IMPORT std::uint32_t kite_deformer_get_render_proxy_count(const void*) noexcept;
MODULE_IMPORT void kite_deformer_rebuild_now(void*) noexcept;

// SplineScatter imports
MODULE_IMPORT std::uint64_t kite_scatter_get_target_uuid(const void*) noexcept;
MODULE_IMPORT void kite_scatter_set_target_uuid(void*, std::uint64_t) noexcept;
MODULE_IMPORT std::uint32_t kite_scatter_get_mode(const void*) noexcept;
MODULE_IMPORT void kite_scatter_set_mode(void*, std::uint32_t) noexcept;
MODULE_IMPORT float* kite_scatter_spacing_ptr(void*) noexcept;
MODULE_IMPORT float* kite_scatter_density_ptr(void*) noexcept;
MODULE_IMPORT std::uint32_t* kite_scatter_seed_ptr(void*) noexcept;
MODULE_IMPORT float* kite_scatter_scale_min_ptr(void*) noexcept;
MODULE_IMPORT float* kite_scatter_scale_max_ptr(void*) noexcept;
MODULE_IMPORT float* kite_scatter_jitter_ptr(void*) noexcept;
MODULE_IMPORT float* kite_scatter_yaw_random_ptr(void*) noexcept;
MODULE_IMPORT float* kite_scatter_cull_dist_ptr(void*) noexcept;
MODULE_IMPORT std::uint32_t kite_scatter_get_flags(const void*) noexcept;
MODULE_IMPORT void kite_scatter_set_flags(void*, std::uint32_t) noexcept;
MODULE_IMPORT std::uint32_t kite_scatter_get_mesh(const void*, char*, std::uint32_t) noexcept;
MODULE_IMPORT void kite_scatter_set_mesh(void*, const char*) noexcept;
MODULE_IMPORT std::uint32_t kite_scatter_get_material(const void*, char*, std::uint32_t) noexcept;
MODULE_IMPORT void kite_scatter_set_material(void*, const char*) noexcept;
MODULE_IMPORT std::uint32_t kite_scatter_get_instance_count(const void*) noexcept;
MODULE_IMPORT void kite_scatter_rebuild_now(void*) noexcept;

namespace KiteSpline::Editor {

inline constexpr const char* kSplinePanelId = "kite.spline/EditMode";
inline constexpr const char* kSplineTemplateId = "kite.spline/SplineTemplate";
inline constexpr const char* kFollowerTemplateId = "kite.spline/FollowerTemplate";
inline constexpr const char* kJunctionTemplateId = "kite.spline/JunctionTemplate";
inline constexpr const char* kWaterTemplateId = "kite.spline/WaterRibbonTemplate";
inline constexpr const char* kScatterTemplateId = "kite.spline/ScatterTemplate";

enum class SurfaceSnapMode : std::uint8_t {
    Off = 0,
    Terrain = 1,
    AnySurface = 2
};

enum class DragHandleKind : std::uint8_t {
    None = 0,
    Point = 1,
    TangentIn = 2,
    TangentOut = 3,
    WidthLeft = 4,
    WidthRight = 5,
    RollArc = 6
};

enum class MagneticSnapKind : std::uint8_t {
    None = 0,
    SplineEndpoint = 1,
    Junction = 2
};

struct MagneticSnapCandidate {
    MagneticSnapKind Kind = MagneticSnapKind::None;
    std::uint64_t TargetEntityUUID = 0u;
    std::uint8_t TargetAttachEnd = 0u; // 0 = start, 1 = end
    float SnappedWorldPos[3]{0.0f, 0.0f, 0.0f};
    float TargetTangentDir[3]{0.0f, 0.0f, 1.0f};
    float Distance = 0.0f;
};

struct HoverHitState {
    std::uint32_t PointIndex = UINT32_MAX;
    DragHandleKind Handle = DragHandleKind::None;
    float WorldPos[3]{0.0f, 0.0f, 0.0f};
    bool HasSnapPreview = false;
    float SnapWorldPos[3]{0.0f, 0.0f, 0.0f};
};

struct SplineUndoAnchor {
    std::uint64_t SceneId = 0u;
    std::uint64_t EntityId = 0u;
    void* ComponentPtr = nullptr;
    std::string Snapshot;
};

struct SplineEditorToolState {
    std::uint32_t SelectedPoint = 0u;
    std::vector<std::uint32_t> SelectedPoints;
    DragHandleKind SelectedHandle = DragHandleKind::Point;
    SurfaceSnapMode SnapMode = SurfaceSnapMode::Terrain;
    bool MagneticSnapEnabled = true;
    bool AutoCreateJunctionOnSnap = true;
    float MagneticSnapRadius = 2.5f;
    bool ProportionalEditEnabled = false;
    float ProportionalRadius = 15.0f;
    MagneticSnapCandidate ActiveMagneticSnap{};
    DragHandleKind ActiveDrag = DragHandleKind::None;
    bool GizmoActiveLastFrame = false;
    bool IsExtrudeDrag = false;
    float DragPlaneY = 0.0f;
    float DragStartWidth = 8.0f;
    float DragStartRollDeg = 0.0f;
    float DragStartWorldPos[3]{0.0f, 0.0f, 0.0f};
    float DragStartRight[3]{1.0f, 0.0f, 0.0f};
    float DragStartUp[3]{0.0f, 1.0f, 0.0f};
    HoverHitState Hover{};
    std::string DragStartSnapshot;
    std::string GizmoDragStartSnapshot;
    SplineUndoAnchor UndoAnchor{};
    bool ShowAdvancedExtrusion = false;
};

extern const Kite::SDK::EditorServices* EditorSvc;
extern const Kite::SDK::RuntimeServices* RuntimeSvc;
extern const Kite::SDK::EditorViewportToolService* ViewportToolsSvc;
extern const Kite::SDK::EditorPanelService* PanelSvc;
extern const Kite::SDK::WorldQueryService* WorldQuerySvc;
extern std::uint64_t EditorOwner;
extern SplineEditorToolState ToolState;

std::string CaptureSnapshot(void* comp);
std::string CaptureJunctionSnapshot(void* comp);
const std::string& EnsureUndoAnchor(std::uint64_t sceneId, std::uint64_t entityId, void* comp);
void PushUndoSnapshot(std::uint64_t sceneId, std::uint64_t entityId, const char* label,
                      std::string before, std::string after);
void PushJunctionUndoSnapshot(std::uint64_t sceneId, std::uint64_t entityId, const char* label,
                              std::string before, std::string after);
void CommitModifiedSpline(std::uint64_t sceneId, std::uint64_t entityId, void* comp, const char* undoLabel);

void SnapPointToTerrainWorld(std::uint64_t sceneId, float inOutWorld3[3]);
void GetEntityWorldTransform(std::uint64_t sceneId, std::uint64_t entityId, Kite::SDK::Transform& outXf);
void LocalToWorld(const Kite::SDK::Transform& t, const float local3[3], float world3[3]);
void WorldToLocal(const Kite::SDK::Transform& t, const float world3[3], float local3[3]);
void* FindSelectedSplineComponent(std::uint64_t sceneId, std::uint64_t selectedEntityUUID);
void* FindSelectedJunctionComponent(std::uint64_t sceneId, std::uint64_t selectedEntityUUID);
void SnapAllPointsToTerrain(std::uint64_t sceneId, std::uint64_t entityId, void* value);
bool HasViewportToolDrawOverlayLines() noexcept;
bool HasViewportToolManipulatePointGizmo() noexcept;
bool HasPanelGetEntityDisplayName() noexcept;
std::string FormatEntityLabel(std::uint64_t sceneId, std::uint64_t entityUuid, const char* fallbackPrefix);

// Shared geometry/picking helpers in SplineEditorSnapAndHandles.cpp
float DistanceRayToPoint(const float origin[3], const float dir[3], const float pt[3], float& outT);
bool RaycastOrGroundPlane(std::uint64_t sceneId,
                          const Kite::SDK::ViewportMouseStatePOD& mouse,
                          float fallbackPlaneY,
                          float outWorld3[3]);
float ComputeDefaultPlaneY(void* comp, const Kite::SDK::Transform& entityXf);
bool PickControlPointHandle(void* comp,
                            const Kite::SDK::Transform& entityXf,
                            const Kite::SDK::ViewportMouseStatePOD& mouse,
                            std::uint32_t& outIdx,
                            float& outWorldY);
void AppendDebugLine(std::vector<Kite::SDK::DebugLineDesc>& lines,
                     const float from[3],
                     const float to[3],
                     const float rgba[4],
                     bool depthTest);
void UpdateSplineHoverState(std::uint64_t sceneId,
                            void* comp,
                            const Kite::SDK::Transform& entityXf,
                            const Kite::SDK::ViewportMouseStatePOD* mouse);
void DrawHoverAndSnapPreviewOverlay(std::uint64_t sceneId,
                                    void* comp,
                                    const Kite::SDK::Transform& entityXf,
                                    const Kite::SDK::ViewportMouseStatePOD* mouse,
                                    std::vector<Kite::SDK::DebugLineDesc>& overlayLines);
bool EvaluateMagneticSnap(std::uint64_t sceneId,
                          std::uint64_t selfSplineEntityId,
                          std::uint32_t draggedKnotIdx,
                          std::uint32_t pointCount,
                          const float worldPos3[3],
                          MagneticSnapCandidate& outCandidate);
bool CommitMagneticSnapBinding(std::uint64_t sceneId,
                               std::uint64_t selfSplineEntityId,
                               void* selfSplineComp,
                               std::uint32_t attachEnd,
                               const MagneticSnapCandidate& candidate);
void AppendMagneticSnapOverlay(const MagneticSnapCandidate& candidate,
                               std::vector<Kite::SDK::DebugLineDesc>& overlayLines);
bool ComputeKnotWorldFrame(void* comp,
                           const Kite::SDK::Transform& entityXf,
                           std::uint32_t knotIdx,
                           float outOriginW[3],
                           float outRightW[3],
                           float outUpW[3],
                           float outTangentW[3],
                           float& outWidth,
                           float& outRollDeg);
DragHandleKind PickWidthOrRollHandle(void* comp,
                                     const Kite::SDK::Transform& entityXf,
                                     std::uint32_t knotIdx,
                                     const Kite::SDK::ViewportMouseStatePOD& mouse,
                                     float outHandleWorld[3]);
void DrawWidthAndRollHandlesOverlay(std::uint64_t sceneId,
                                    void* comp,
                                    const Kite::SDK::Transform& entityXf,
                                    std::uint32_t knotIdx,
                                    std::vector<Kite::SDK::DebugLineDesc>& overlayLines);
void ApplyProportionalKnotDelta(void* comp,
                                std::uint32_t centerIdx,
                                const float deltaLocal[3],
                                float deltaWidth,
                                float deltaRollDeg,
                                float radius);

// Junction viewport tool hooks in SplineEditorJunctionTool.cpp
bool IsJunctionToolActive(std::uint64_t sceneId, std::uint64_t selectedEntityUUID);
bool JunctionToolWantsCapture(std::uint64_t sceneId, const Kite::SDK::ViewportMouseStatePOD* mouse);
bool JunctionToolOnViewportEvent(std::uint64_t sceneId, std::uint64_t selectedEntityUUID,
                                 const Kite::SDK::ViewportMouseStatePOD* mouse);
void JunctionToolOnDrawOverlay(std::uint64_t sceneId, std::uint64_t selectedEntityUUID,
                               const Kite::SDK::ViewportMouseStatePOD* mouse);
void JunctionToolOnDeactivated(const Kite::SDK::EditorPanelContextPOD* ctx);

bool ToolIsActive(void*, std::uint64_t sceneId, std::uint64_t selectedEntityUUID);
bool ToolWantsCapture(void*, std::uint64_t sceneId, const Kite::SDK::ViewportMouseStatePOD* mouse);
bool ToolOnViewportEvent(void*, std::uint64_t sceneId, std::uint64_t selectedEntityUUID,
                         const Kite::SDK::ViewportMouseStatePOD* mouse);
void ToolOnDrawOverlay(void*, std::uint64_t sceneId, std::uint64_t selectedEntityUUID,
                       const Kite::SDK::ViewportMouseStatePOD* mouse);
void OnSplineModeDeactivated(void*, const Kite::SDK::EditorPanelContextPOD* ctx);

void DrawSplineInspector(void*, Kite::SDK::EntityRef entity, void* value);
void DrawExtrudeInspector(void*, Kite::SDK::EntityRef entity, void* value);
void DrawDeformerInspector(void*, Kite::SDK::EntityRef entity, void* value);
void DrawFollowerInspector(void*, Kite::SDK::EntityRef entity, void* value);
void DrawJunctionInspector(void*, Kite::SDK::EntityRef entity, void* value);
void DrawWaterRibbonInspector(void*, Kite::SDK::EntityRef entity, void* value);
void DrawScatterInspector(void*, Kite::SDK::EntityRef entity, void* value);

} // namespace KiteSpline::Editor
