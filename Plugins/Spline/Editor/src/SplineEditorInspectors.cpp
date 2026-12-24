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
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace KiteSpline::Editor {
namespace {

bool DragOptionalFloat(const char* label, float* ptr, float speed) {
    return (ptr && EditorSvc && EditorSvc->DragFloat) ? EditorSvc->DragFloat(EditorSvc->User, label, ptr, speed) : false;
}

bool PickerField(const char* label, std::uint32_t (*getter)(const void*, char*, std::uint32_t),
                 void (*setter)(void*, const char*), void* value, const char* extFilter) {
    if (!ViewportToolsSvc || !ViewportToolsSvc->AssetPicker) return false;
    char buf[256]{};
    (void)getter(value, buf, sizeof(buf));
    if (ViewportToolsSvc->AssetPicker(ViewportToolsSvc->User, EditorOwner, label, buf, sizeof(buf), extFilter)) {
        setter(value, buf);
        return true;
    }
    return false;
}

bool SectionOpen(const char* label, bool defaultOpen) {
    if (PanelSvc && PanelSvc->SectionHeader && EditorOwner != 0u) {
        return PanelSvc->SectionHeader(PanelSvc->User, EditorOwner, label, defaultOpen);
    }
    return true;
}

bool DrawComboBox(const char* label, std::int32_t* idx, const char* const* items, std::uint32_t count) {
    if (ViewportToolsSvc && ViewportToolsSvc->Combo) {
        return ViewportToolsSvc->Combo(ViewportToolsSvc->User, EditorOwner, label, idx, items, count);
    }
    if (PanelSvc && PanelSvc->Combo && EditorOwner != 0u) {
        return PanelSvc->Combo(PanelSvc->User, EditorOwner, label, idx, items, count);
    }
    return false;
}

bool DrawTargetSplinePicker(std::uint64_t sceneId,
                            std::uint64_t selfEntityId,
                            bool allowSameEntity,
                            std::uint64_t currentTargetUuid,
                            std::uint64_t& outNewUuid,
                            const char* label = "Target Spline") {
    outNewUuid = currentTargetUuid;
    const bool hasCombo = (ViewportToolsSvc && ViewportToolsSvc->Combo) ||
                          (PanelSvc && PanelSvc->Combo && EditorOwner != 0u);
    if (!PanelSvc || !PanelSvc->FindEntitiesWithComponent || EditorOwner == 0u || !hasCombo) {
        if (EditorSvc && EditorSvc->Text) {
            char buf[96]{};
            if (currentTargetUuid == 0u) {
                std::snprintf(buf, sizeof(buf), "%s: %s", label, allowSameEntity ? "(Same Entity)" : "(None)");
            } else {
                std::snprintf(buf, sizeof(buf), "%s: Spline #%llu", label,
                              static_cast<unsigned long long>(currentTargetUuid));
            }
            EditorSvc->Text(EditorSvc->User, buf);
        }
        return false;
    }

    std::array<std::uint64_t, 64> discovered{};
    std::uint32_t total = 0u;
    const bool ok = (sceneId != 0u) &&
        (PanelSvc->FindEntitiesWithComponent(
             PanelSvc->User, EditorOwner, sceneId, "kite.spline/Spline",
             discovered.data(), static_cast<std::uint32_t>(discovered.size()), &total) ==
         Kite::SDK::EditorPanelStatus::Ok);
    const std::uint32_t count = ok
        ? std::min<std::uint32_t>(total, static_cast<std::uint32_t>(discovered.size()))
        : 0u;

    std::vector<std::uint64_t> optionIds;
    std::vector<std::string> optionLabels;
    optionIds.reserve(count + 2u);
    optionLabels.reserve(count + 2u);

    optionIds.push_back(0u);
    optionLabels.push_back(allowSameEntity ? "(Same Entity)" : "(None)");

    std::int32_t selectedIdx = 0;
    bool foundCurrent = (currentTargetUuid == 0u);
    for (std::uint32_t i = 0u; i < count; ++i) {
        const std::uint64_t uid = discovered[i];
        std::string text = FormatEntityLabel(sceneId, uid, "Spline");
        if (uid == selfEntityId) {
            text += " (This)";
        }
        if (uid == currentTargetUuid) {
            selectedIdx = static_cast<std::int32_t>(optionIds.size());
            foundCurrent = true;
        }
        optionIds.push_back(uid);
        optionLabels.push_back(std::move(text));
    }

    if (!foundCurrent && currentTargetUuid != 0u) {
        char missing[96]{};
        std::snprintf(missing, sizeof(missing), "Missing Spline #%llu",
                      static_cast<unsigned long long>(currentTargetUuid));
        selectedIdx = static_cast<std::int32_t>(optionIds.size());
        optionIds.push_back(currentTargetUuid);
        optionLabels.emplace_back(missing);
    }

    std::vector<const char*> ptrs(optionLabels.size());
    for (std::size_t i = 0u; i < optionLabels.size(); ++i) {
        ptrs[i] = optionLabels[i].c_str();
    }

    if (DrawComboBox(label, &selectedIdx, ptrs.data(), static_cast<std::uint32_t>(ptrs.size())) &&
        selectedIdx >= 0 && static_cast<std::size_t>(selectedIdx) < optionIds.size()) {
        const std::uint64_t nextUuid = optionIds[static_cast<std::size_t>(selectedIdx)];
        if (nextUuid != currentTargetUuid) {
            outNewUuid = nextUuid;
            return true;
        }
    }
    return false;
}

} // namespace

void DrawSplineInspector(void*, Kite::SDK::EntityRef entity, void* value) {
    if (!EditorSvc || !value) return;
    EditorSvc->Text(EditorSvc->User, "Spline Curve");
    const std::string before = EnsureUndoAnchor(entity.Scene, entity.Entity, value);
    bool modified = false;

    const bool closedLoop = kite_spline_get_closed(value);
    static const char* const kModes[] = {"Linear", "CatmullRom", "CubicBezier", "Hermite"};
    const std::uint32_t mode = std::min<std::uint32_t>(kite_spline_get_mode(value), 3u);
    char infoBuf[128]{};
    std::snprintf(infoBuf, sizeof(infoBuf), "Points: %u | Mode: %s | Closed: %s",
                  kite_spline_get_point_count(value), kModes[mode], closedLoop ? "Yes" : "No");
    EditorSvc->Text(EditorSvc->User, infoBuf);

    if (PanelSvc && PanelSvc->SetActiveMode && EditorOwner != 0u &&
        EditorSvc->Button && EditorSvc->Button(EditorSvc->User, "Open Spline Edit Mode")) {
        PanelSvc->SetActiveMode(PanelSvc->User, EditorOwner, kSplinePanelId);
    }

    if (SectionOpen("Curve Settings", true)) {
        if (ViewportToolsSvc) {
            std::int32_t modeIdx = static_cast<std::int32_t>(mode);
            if (ViewportToolsSvc->Combo &&
                ViewportToolsSvc->Combo(ViewportToolsSvc->User, EditorOwner, "Interpolation", &modeIdx, kModes, 4u)) {
                kite_spline_set_mode(value, static_cast<std::uint32_t>(modeIdx));
                modified = true;
            }
            std::uint8_t closed = closedLoop ? 1u : 0u;
            if (ViewportToolsSvc->Checkbox &&
                ViewportToolsSvc->Checkbox(ViewportToolsSvc->User, EditorOwner, "Closed Loop", &closed)) {
                kite_spline_set_closed(value, closed != 0u);
                modified = true;
            }
            static const char* const kAxes[] = {"-Z", "+Z", "+X", "-X", "+Y", "-Y"};
            std::int32_t fwdAxis = static_cast<std::int32_t>(kite_spline_get_forward_axis(value));
            if (ViewportToolsSvc->Combo &&
                ViewportToolsSvc->Combo(ViewportToolsSvc->User, EditorOwner, "Forward Axis", &fwdAxis, kAxes, 6u)) {
                kite_spline_set_forward_axis(value, static_cast<std::uint32_t>(std::clamp(fwdAxis, 0, 5)));
                modified = true;
            }
            if (ViewportToolsSvc->SliderFloat) {
                if (float* tension = kite_spline_tension_ptr(value)) {
                    modified |= ViewportToolsSvc->SliderFloat(ViewportToolsSvc->User, EditorOwner, "Catmull Tension", tension, 0.0f, 1.0f);
                }
            }
        }
        modified |= DragOptionalFloat("Default width", kite_spline_width(value), 0.1f);
        modified |= DragOptionalFloat("Step distance", kite_spline_step(value), 0.05f);
        if (ViewportToolsSvc && ViewportToolsSvc->Combo) {
            static const char* const kSnapModes[] = {"Off", "Terrain", "AnySurface"};
            std::int32_t snapIdx = static_cast<std::int32_t>(ToolState.SnapMode);
            if (ViewportToolsSvc->Combo(ViewportToolsSvc->User, EditorOwner, "Surface Snap", &snapIdx, kSnapModes, 3u)) {
                ToolState.SnapMode = static_cast<SurfaceSnapMode>(std::clamp(snapIdx, 0, 2));
            }
        }
    }

    if (SectionOpen("Selected Knot", true)) {
        const std::uint32_t count = kite_spline_get_point_count(value);
        if (count > 0u) {
            if (ToolState.SelectedPoint >= count) ToolState.SelectedPoint = count - 1u;
            float pos[3]{}, tin[3]{}, tout[3]{};
            float width = 8.0f, roll = 0.0f;
            if (kite_spline_get_point(value, ToolState.SelectedPoint, pos, tin, tout, &width, &roll)) {
                bool ptChanged = false;
                if (ViewportToolsSvc) {
                    static const char* const kKnotModes[] = {"Auto", "Linear", "Mirrored", "Aligned", "Free"};
                    std::int32_t kMode = static_cast<std::int32_t>(
                        kite_spline_get_point_tangent_mode(value, ToolState.SelectedPoint));
                    if (ViewportToolsSvc->Combo &&
                        ViewportToolsSvc->Combo(ViewportToolsSvc->User, EditorOwner, "Knot Tangent Mode", &kMode, kKnotModes, 5u)) {
                        kite_spline_set_point_tangent_mode(value, ToolState.SelectedPoint, static_cast<std::uint32_t>(std::clamp(kMode, 0, 4)));
                        modified = true;
                    }
                    if (ViewportToolsSvc->DragVec3 &&
                        ViewportToolsSvc->DragVec3(ViewportToolsSvc->User, EditorOwner, "Point Pos", pos, 0.1f)) {
                        ptChanged = true;
                    }
                    if (mode >= 2u && ViewportToolsSvc->DragVec3) {
                        if (ViewportToolsSvc->DragVec3(ViewportToolsSvc->User, EditorOwner, "Tangent In", tin, 0.1f)) {
                            kite_spline_set_point_tangent_handle(value, ToolState.SelectedPoint, false, tin);
                            modified = true;
                        }
                        if (ViewportToolsSvc->DragVec3(ViewportToolsSvc->User, EditorOwner, "Tangent Out", tout, 0.1f)) {
                            kite_spline_set_point_tangent_handle(value, ToolState.SelectedPoint, true, tout);
                            modified = true;
                        }
                    }
                    if (ViewportToolsSvc->SliderFloat &&
                        ViewportToolsSvc->SliderFloat(ViewportToolsSvc->User, EditorOwner, "Point Roll (deg)", &roll, -60.0f, 60.0f)) {
                        ptChanged = true;
                    }
                }
                if (EditorSvc->DragFloat(EditorSvc->User, "Point Width", &width, 0.1f)) {
                    ptChanged = true;
                }
                float heightScale = kite_spline_get_point_height_scale(value, ToolState.SelectedPoint);
                if (EditorSvc->DragFloat(EditorSvc->User, "Point Height Scale", &heightScale, 0.02f)) {
                    modified |= kite_spline_set_point_height_scale(value, ToolState.SelectedPoint, heightScale);
                }
                if (ptChanged) {
                    kite_spline_set_point(value, ToolState.SelectedPoint, pos, nullptr, nullptr, width, roll);
                    modified = true;
                }
            }
        }
    }

    if (SectionOpen("Patrol / Waypoint Metadata", false)) {
        const std::uint32_t count = kite_spline_get_point_count(value);
        if (count > 0u) {
            if (ToolState.SelectedPoint >= count) ToolState.SelectedPoint = count - 1u;
            float dwellSec = kite_spline_get_point_custom_attr(value, ToolState.SelectedPoint, 0u);
            float speedHint = kite_spline_get_point_custom_attr(value, ToolState.SelectedPoint, 1u);
            std::uint8_t oneWay = (kite_spline_get_point_custom_attr(value, ToolState.SelectedPoint, 2u) > 0.5f) ? 1u : 0u;
            if (EditorSvc->DragFloat(EditorSvc->User, "Dwell Time (s)", &dwellSec, 0.1f)) {
                dwellSec = std::max(0.0f, dwellSec);
                modified |= kite_spline_set_point_custom_attr(value, ToolState.SelectedPoint, 0u, dwellSec);
            }
            if (EditorSvc->DragFloat(EditorSvc->User, "Speed Hint (m/s)", &speedHint, 0.1f)) {
                speedHint = std::max(0.0f, speedHint);
                modified |= kite_spline_set_point_custom_attr(value, ToolState.SelectedPoint, 1u, speedHint);
            }
            if (ViewportToolsSvc && ViewportToolsSvc->Checkbox &&
                ViewportToolsSvc->Checkbox(ViewportToolsSvc->User, EditorOwner, "One-Way Patrol", &oneWay)) {
                modified |= kite_spline_set_point_custom_attr(value, ToolState.SelectedPoint, 2u, oneWay ? 1.0f : 0.0f);
            }
        }
    }

    if (PanelSvc && PanelSvc->Separator && EditorOwner != 0u) {
        PanelSvc->Separator(PanelSvc->User, EditorOwner);
    }
    if (EditorSvc->Button) {
        if (EditorSvc->Button(EditorSvc->User, "Add Point")) {
            const std::uint32_t count = kite_spline_get_point_count(value);
            float lastPos[3]{0.0f, 0.0f, 0.0f};
            if (count > 0u) kite_spline_get_point(value, count - 1u, lastPos, nullptr, nullptr, nullptr, nullptr);
            lastPos[0] += 5.0f;
            if (kite_spline_insert_point(value, count, lastPos)) {
                ToolState.SelectedPoint = count;
                ToolState.SelectedPoints.assign(1u, count);
                ToolState.SelectedHandle = DragHandleKind::Point;
                modified = true;
            }
        }
        if (EditorSvc->Button(EditorSvc->User, "Reverse Spline")) { kite_spline_reverse(value); modified = true; }
        if (EditorSvc->Button(EditorSvc->User, "Smooth Positions")) { modified |= kite_spline_smooth(value, 1u, 0.5f); }
        if (EditorSvc->Button(EditorSvc->User, "Resample Uniform (5m)")) { modified |= kite_spline_resample(value, 5.0f); }
        if (EditorSvc->Button(EditorSvc->User, "Snap Points to Terrain")) {
            SnapAllPointsToTerrain(entity.Scene, entity.Entity, value);
            modified = true;
        }
    }

    char legacyDefBuf[256]{};
    kite_spline_get_deformer_mesh(value, legacyDefBuf, sizeof(legacyDefBuf));
    const std::uint32_t legacyFlags = kite_spline_get_bool_flags(value);
    const bool hasLegacyEmbedded = ((legacyFlags & 1u) != 0u) || (legacyDefBuf[0] != '\0');
    if (hasLegacyEmbedded && SectionOpen("Legacy Embedded Road / Deformer", false)) {
        EditorSvc->Text(EditorSvc->User, "Legacy embedded geometry active. Prefer SplineExtrude / SplineMeshDeformer components.");
        if ((legacyFlags & 1u) != 0u && EditorSvc->Button &&
            EditorSvc->Button(EditorSvc->User, "Disable Legacy Extrusion")) {
            kite_spline_set_bool_flags(value, legacyFlags & ~1u);
            modified = true;
        }
        if (legacyDefBuf[0] != '\0' && EditorSvc->Button &&
            EditorSvc->Button(EditorSvc->User, "Clear Legacy Deformer Mesh")) {
            kite_spline_set_deformer_mesh(value, "");
            modified = true;
        }
    }

    if (modified) {
        CommitModifiedSpline(entity.Scene, entity.Entity, value, "Edit Spline");
        (void)before;
    }
}

void DrawExtrudeInspector(void*, Kite::SDK::EntityRef entity, void* value) {
    if (!EditorSvc || !value) return;
    EditorSvc->Text(EditorSvc->User, "Spline Extrude (Road / Profile)");
    bool changed = false;

    std::uint64_t nextTarget = 0u;
    if (DrawTargetSplinePicker(entity.Scene, entity.Entity, true, kite_extrude_get_target_uuid(value), nextTarget)) {
        kite_extrude_set_target_uuid(value, nextTarget);
        changed = true;
    }

    if (SectionOpen("Profile & Material", true)) {
        static const char* const kProfiles[] = {"FlatRoad", "CrownedRoadWithCurbs", "TrenchChannel", "CustomPolyline"};
        const std::uint32_t profIdx = std::min<std::uint32_t>(kite_extrude_get_profile(value), 3u);
        std::int32_t prof = static_cast<std::int32_t>(profIdx);
        if (ViewportToolsSvc && ViewportToolsSvc->Combo &&
            ViewportToolsSvc->Combo(ViewportToolsSvc->User, EditorOwner, "Profile", &prof, kProfiles, 4u)) {
            kite_extrude_set_profile(value, static_cast<std::uint32_t>(std::clamp(prof, 0, 3)));
            changed = true;
        }
        changed |= DragOptionalFloat("Width Override (0=Spline)", kite_extrude_width_override_ptr(value), 0.1f);
        changed |= DragOptionalFloat("Step Override (0=Spline)", kite_extrude_step_override_ptr(value), 0.05f);
        changed |= PickerField("Material", &kite_extrude_get_material, &kite_extrude_set_material, value, ".kiteasset");

        const std::uint32_t slotCount = kite_extrude_get_material_slot_count(value);
        char slotHdr[64]{};
        std::snprintf(slotHdr, sizeof(slotHdr), "Material Slots: %u", slotCount);
        EditorSvc->Text(EditorSvc->User, slotHdr);
        for (std::uint32_t s = 0u; s < slotCount; ++s) {
            char slotBuf[256]{};
            char lbl[32]{};
            (void)kite_extrude_get_material_slot(value, s, slotBuf, sizeof(slotBuf));
            std::snprintf(lbl, sizeof(lbl), "Slot %u", s);
            if (ViewportToolsSvc && ViewportToolsSvc->AssetPicker &&
                ViewportToolsSvc->AssetPicker(ViewportToolsSvc->User, EditorOwner, lbl, slotBuf, sizeof(slotBuf), ".kiteasset")) {
                changed |= kite_extrude_set_material_slot(value, s, slotBuf);
            }
        }
        if (EditorSvc->Button && EditorSvc->Button(EditorSvc->User, "Add Material Slot")) {
            changed |= kite_extrude_add_material_slot(value, "");
        }
        if (slotCount > 0u && EditorSvc->Button && EditorSvc->Button(EditorSvc->User, "Remove Last Slot")) {
            changed |= kite_extrude_remove_material_slot(value, slotCount - 1u);
        }

        if (profIdx == 3u) {
            const std::uint32_t pCount = kite_extrude_get_custom_profile_count(value);
            char pHdr[64]{};
            std::snprintf(pHdr, sizeof(pHdr), "Custom Profile Vertices: %u", pCount);
            EditorSvc->Text(EditorSvc->User, pHdr);
            for (std::uint32_t k = 0u; k < std::min<std::uint32_t>(pCount, 12u); ++k) {
                float px = 0.0f, py = 0.0f, pu = 0.0f;
                std::uint32_t pslot = 0u;
                if (kite_extrude_get_custom_profile_vertex(value, k, &px, &py, &pu, &pslot)) {
                    float xyU[3]{px, py, pu};
                    char pLbl[32]{};
                    std::snprintf(pLbl, sizeof(pLbl), "Prof[%u] X/Y/U", k);
                    if (ViewportToolsSvc && ViewportToolsSvc->DragVec3 &&
                        ViewportToolsSvc->DragVec3(ViewportToolsSvc->User, EditorOwner, pLbl, xyU, 0.05f)) {
                        changed |= kite_extrude_set_custom_profile_vertex(value, k, xyU[0], xyU[1], xyU[2], pslot);
                    }
                }
            }
            if (EditorSvc->Button && EditorSvc->Button(EditorSvc->User, "Add Profile Vertex")) {
                changed |= kite_extrude_add_custom_profile_vertex(value, 0.0f, 0.0f, 0.5f, 0u);
            }
        }
    }

    if (SectionOpen("Mesh & Collider", false)) {
        if (ViewportToolsSvc) {
            std::uint32_t flags = kite_extrude_get_flags(value);
            auto flagBox = [&](const char* label, std::uint32_t bit) {
                if (!ViewportToolsSvc->Checkbox) return;
                std::uint8_t v = (flags & (1u << bit)) ? 1u : 0u;
                if (ViewportToolsSvc->Checkbox(ViewportToolsSvc->User, EditorOwner, label, &v)) {
                    if (v) flags |= (1u << bit);
                    else flags &= ~(1u << bit);
                    kite_extrude_set_flags(value, flags);
                    changed = true;
                }
            };
            flagBox("Generate Collider", 0u);
            flagBox("Export Nav Road", 1u);
            flagBox("Start Cap", 2u);
            flagBox("End Cap", 3u);
        }
        changed |= DragOptionalFloat("UV Tile Length", kite_extrude_uv_tile_ptr(value), 0.1f);
        changed |= DragOptionalFloat("Curvature Tolerance", kite_extrude_curvature_tol_ptr(value), 0.002f);
        changed |= DragOptionalFloat("Chunk Length (m)", kite_extrude_chunk_length_ptr(value), 1.0f);
        changed |= DragOptionalFloat("Crease Angle (deg)", kite_extrude_crease_angle_ptr(value), 0.5f);
    }

    if (changed || (EditorSvc->Button && EditorSvc->Button(EditorSvc->User, "Rebuild Extruded Mesh"))) {
        kite_extrude_rebuild_now(value);
    }
}

void DrawDeformerInspector(void*, Kite::SDK::EntityRef entity, void* value) {
    if (!EditorSvc || !value) return;
    EditorSvc->Text(EditorSvc->User, "Spline Mesh Deformer (Pipes / Rails / Cables)");
    bool changed = false;

    std::uint64_t nextTarget = 0u;
    if (DrawTargetSplinePicker(entity.Scene, entity.Entity, true, kite_deformer_get_target_uuid(value), nextTarget)) {
        kite_deformer_set_target_uuid(value, nextTarget);
        changed = true;
    }

    if (SectionOpen("Mesh & Axis", true)) {
        changed |= PickerField("Source Mesh", &kite_deformer_get_mesh, &kite_deformer_set_mesh, value, ".kiteasset,.kitebin");
        changed |= PickerField("Material", &kite_deformer_get_material, &kite_deformer_set_material, value, ".kiteasset");
        changed |= PickerField("Start Cap Mesh", &kite_deformer_get_start_cap_mesh, &kite_deformer_set_start_cap_mesh, value, ".kiteasset,.kitebin");
        changed |= PickerField("End Cap Mesh", &kite_deformer_get_end_cap_mesh, &kite_deformer_set_end_cap_mesh, value, ".kiteasset,.kitebin");

        static const char* const kDefAxes[] = {"AutoLongest", "+Z", "-Z", "+X", "-X"};
        std::int32_t defAxis = static_cast<std::int32_t>(kite_deformer_get_axis(value));
        if (ViewportToolsSvc && ViewportToolsSvc->Combo &&
            ViewportToolsSvc->Combo(ViewportToolsSvc->User, EditorOwner, "Deform Axis", &defAxis, kDefAxes, 5u)) {
            kite_deformer_set_axis(value, static_cast<std::uint32_t>(std::clamp(defAxis, 0, 4)));
            changed = true;
        }
    }

    if (SectionOpen("Placement & Physics", false)) {
        changed |= DragOptionalFloat("Spacing (m, 0=Auto)", kite_deformer_spacing_ptr(value), 0.1f);
        changed |= DragOptionalFloat("Lateral Offset", kite_deformer_lateral_ptr(value), 0.05f);
        changed |= DragOptionalFloat("Vertical Offset", kite_deformer_vertical_ptr(value), 0.05f);
        if (ViewportToolsSvc && ViewportToolsSvc->SliderFloat) {
            if (float* r0 = kite_deformer_range_start_ptr(value)) {
                changed |= ViewportToolsSvc->SliderFloat(ViewportToolsSvc->User, EditorOwner, "Range Start [0..1]", r0, 0.0f, 1.0f);
            }
            if (float* r1 = kite_deformer_range_end_ptr(value)) {
                changed |= ViewportToolsSvc->SliderFloat(ViewportToolsSvc->User, EditorOwner, "Range End [0..1]", r1, 0.0f, 1.0f);
            }
        }
        changed |= DragOptionalFloat("Chunk Length (m)", kite_deformer_chunk_length_ptr(value), 1.0f);
        if (ViewportToolsSvc && ViewportToolsSvc->Checkbox) {
            std::uint32_t flags = kite_deformer_get_flags(value);
            auto flagBox = [&](const char* label, std::uint32_t bit) {
                std::uint8_t v = (flags & (1u << bit)) ? 1u : 0u;
                if (ViewportToolsSvc->Checkbox(ViewportToolsSvc->User, EditorOwner, label, &v)) {
                    if (v) flags |= (1u << bit);
                    else flags &= ~(1u << bit);
                    kite_deformer_set_flags(value, flags);
                    changed = true;
                }
            };
            flagBox("Scale To Width", 0u);
            flagBox("Generate Collider", 1u);
        }
    }

    if (changed || (EditorSvc->Button && EditorSvc->Button(EditorSvc->User, "Rebuild Deformed Mesh"))) {
        kite_deformer_rebuild_now(value);
    }
}

void DrawFollowerInspector(void*, Kite::SDK::EntityRef entity, void* value) {
    if (!EditorSvc || !value) return;
    EditorSvc->Text(EditorSvc->User, "Spline Follower 2.0");
    bool previewDirty = false;

    std::uint64_t nextTarget = 0u;
    if (DrawTargetSplinePicker(entity.Scene, entity.Entity, false, kite_follower_get_target_uuid(value), nextTarget)) {
        kite_follower_set_target_uuid(value, nextTarget);
        previewDirty = true;
    }
    if (float* sp = kite_follower_speed_ptr(value)) (void)EditorSvc->DragFloat(EditorSvc->User, "Speed (m/s)", sp, 0.2f);
    if (float* dur = kite_follower_duration_ptr(value)) (void)EditorSvc->DragFloat(EditorSvc->User, "Duration (s, >0 overrides Speed)", dur, 0.1f);
    if (float* dist = kite_follower_distance_ptr(value)) {
        previewDirty |= EditorSvc->DragFloat(EditorSvc->User, "Distance (m)", dist, 0.25f);
    }
    if (ViewportToolsSvc && ViewportToolsSvc->SliderFloat) {
        if (float* prog = kite_follower_progress_ptr(value)) {
            previewDirty |= ViewportToolsSvc->SliderFloat(ViewportToolsSvc->User, EditorOwner, "Progress [0..1]", prog, 0.0f, 1.0f);
        }
    }
    if (float* lat = kite_follower_lateral_ptr(value)) {
        previewDirty |= EditorSvc->DragFloat(EditorSvc->User, "Lateral Offset", lat, 0.1f);
    }
    if (float* vert = kite_follower_vertical_ptr(value)) {
        previewDirty |= EditorSvc->DragFloat(EditorSvc->User, "Vertical Offset", vert, 0.1f);
    }

    if (ViewportToolsSvc) {
        static const char* kLoopModes[] = {"Clamp", "Loop", "PingPong"};
        std::int32_t loopMode = static_cast<std::int32_t>(kite_follower_get_loop_mode(value));
        if (ViewportToolsSvc->Combo &&
            ViewportToolsSvc->Combo(ViewportToolsSvc->User, EditorOwner, "Loop Mode", &loopMode, kLoopModes, 3u)) {
            kite_follower_set_loop_mode(value, static_cast<std::uint32_t>(std::clamp(loopMode, 0, 2)));
        }
        static const char* kEaseModes[] = {"Linear", "EaseIn", "EaseOut", "EaseInOut"};
        std::int32_t easeMode = static_cast<std::int32_t>(kite_follower_get_ease_mode(value));
        if (ViewportToolsSvc->Combo &&
            ViewportToolsSvc->Combo(ViewportToolsSvc->User, EditorOwner, "Ease Mode", &easeMode, kEaseModes, 4u)) {
            kite_follower_set_ease_mode(value, static_cast<std::uint32_t>(std::clamp(easeMode, 0, 3)));
            previewDirty = true;
        }
        static const char* kAxes[] = {"-Z", "+Z", "+X", "-X", "+Y", "-Y"};
        std::int32_t fwdAxis = static_cast<std::int32_t>(kite_follower_get_forward_axis(value));
        if (ViewportToolsSvc->Combo &&
            ViewportToolsSvc->Combo(ViewportToolsSvc->User, EditorOwner, "Forward Axis", &fwdAxis, kAxes, 6u)) {
            kite_follower_set_forward_axis(value, static_cast<std::uint32_t>(std::clamp(fwdAxis, 0, 5)));
            previewDirty = true;
        }
        std::uint32_t flags = kite_follower_get_flags(value);
        auto checkBit = [&](const char* lbl, std::uint32_t bit) {
            if (!ViewportToolsSvc->Checkbox) return;
            std::uint8_t v = (flags & (1u << bit)) ? 1u : 0u;
            if (ViewportToolsSvc->Checkbox(ViewportToolsSvc->User, EditorOwner, lbl, &v)) {
                if (v) flags |= (1u << bit);
                else flags &= ~(1u << bit);
                kite_follower_set_flags(value, flags);
                previewDirty = true;
            }
        };
        checkBit("Align To Tangent", 0u);
        checkBit("Apply Banking", 1u);
        checkBit("Use Kinematic Physics", 2u);
        checkBit("Preview in Edit Mode", 3u);

        if ((flags & (1u << 3u)) != 0u && previewDirty) {
            (void)kite_follower_apply_preview(value, entity.Scene, entity.Entity);
        }
    }
    if (EditorSvc->Button && EditorSvc->Button(EditorSvc->User, "Snap Preview to Spline")) {
        (void)kite_follower_apply_preview(value, entity.Scene, entity.Entity);
    }
}

void DrawJunctionInspector(void*, Kite::SDK::EntityRef entity, void* value) {
    if (!EditorSvc || !value) return;
    EditorSvc->Text(EditorSvc->User, "Road Junction (T / X / Y / Roundabout)");
    bool changed = false;

    if (ViewportToolsSvc && ViewportToolsSvc->Combo) {
        static const char* kTopos[] = {"T-Junction", "X-Junction", "Y-Junction", "Roundabout"};
        std::int32_t topo = static_cast<std::int32_t>(kite_junction_get_topology(value));
        if (ViewportToolsSvc->Combo(ViewportToolsSvc->User, EditorOwner, "Topology", &topo, kTopos, 4u)) {
            changed |= kite_junction_set_topology(value, static_cast<std::uint8_t>(std::clamp(topo, 0, 3)));
        }
    }
    changed |= DragOptionalFloat("Fillet Radius", kite_junction_fillet_ptr(value), 0.1f);
    changed |= DragOptionalFloat("Inner Island Radius", kite_junction_island_ptr(value), 0.1f);
    changed |= DragOptionalFloat("Default Width", kite_junction_default_width_ptr(value), 0.1f);

    if (ViewportToolsSvc) {
        changed |= PickerField("Material", &kite_junction_get_material, &kite_junction_set_material, value, ".kiteasset");
        changed |= PickerField("Surface Tag", &kite_junction_get_surface_tag, &kite_junction_set_surface_tag, value, "");

        std::uint32_t jFlags = kite_junction_get_flags(value);
        auto jBit = [&](const char* lbl, std::uint32_t bit) {
            if (!ViewportToolsSvc->Checkbox) return;
            std::uint8_t v = (jFlags & (1u << bit)) ? 1u : 0u;
            if (ViewportToolsSvc->Checkbox(ViewportToolsSvc->User, EditorOwner, lbl, &v)) {
                if (v) jFlags |= (1u << bit);
                else jFlags &= ~(1u << bit);
                kite_junction_set_flags(value, jFlags);
                changed = true;
            }
        };
        jBit("Generate Collider", 0u);
        jBit("Export Nav Road", 1u);
    }

    const std::uint32_t armCount = kite_junction_get_arm_count(value);
    char armHdr[64]{};
    std::snprintf(armHdr, sizeof(armHdr), "Junction Arms: %u", armCount);
    EditorSvc->Text(EditorSvc->User, armHdr);
    for (std::uint32_t i = 0u; i < armCount; ++i) {
        std::uint64_t uuid = 0u;
        std::uint8_t attachEnd = 1u, crosswalk = 1u;
        float w = 8.0f, ang = 0.0f, roll = 0.0f;
        if (kite_junction_get_arm(value, i, &uuid, &attachEnd, &w, &ang, &roll, &crosswalk)) {
            char spLbl[48]{};
            std::snprintf(spLbl, sizeof(spLbl), "Arm[%u] Spline", i);
            std::uint64_t nextUuid = uuid;
            if (DrawTargetSplinePicker(entity.Scene, entity.Entity, false, uuid, nextUuid, spLbl)) {
                changed |= kite_junction_set_arm(value, i, nextUuid, attachEnd, w, ang, roll, crosswalk);
                uuid = nextUuid;
            }
            float armVals[3]{w, ang, roll};
            char lbl[48]{};
            std::snprintf(lbl, sizeof(lbl), "Arm[%u] W/Ang/Roll", i);
            if (ViewportToolsSvc && ViewportToolsSvc->DragVec3 &&
                ViewportToolsSvc->DragVec3(ViewportToolsSvc->User, EditorOwner, lbl, armVals, 0.25f)) {
                changed |= kite_junction_set_arm(value, i, uuid, attachEnd, armVals[0], armVals[1], armVals[2], crosswalk);
            }
        }
    }
    if (EditorSvc->Button && EditorSvc->Button(EditorSvc->User, "Add Junction Arm")) {
        changed |= kite_junction_add_arm(value, 0u, 1u, 8.0f, static_cast<float>(armCount) * 90.0f, 0.0f);
    }
    if (armCount > 0u && EditorSvc->Button && EditorSvc->Button(EditorSvc->User, "Remove Last Arm")) {
        changed |= kite_junction_remove_arm(value, armCount - 1u);
    }
    if (EditorSvc->Button && EditorSvc->Button(EditorSvc->User, "Snap Arms to Junction")) {
        changed |= kite_junction_snap_connected_arms(value);
    }
    if (changed || (EditorSvc->Button && EditorSvc->Button(EditorSvc->User, "Rebuild Junction"))) {
        kite_junction_rebuild_now(value);
    }
}

void DrawWaterRibbonInspector(void*, Kite::SDK::EntityRef entity, void* value) {
    if (!EditorSvc || !value) return;
    EditorSvc->Text(EditorSvc->User, "Spline Water Ribbon & Buoyancy Volume");
    bool changed = false;

    std::uint64_t nextTarget = 0u;
    if (DrawTargetSplinePicker(entity.Scene, entity.Entity, true, kite_water_get_target_uuid(value), nextTarget)) {
        kite_water_set_target_uuid(value, nextTarget);
        changed = true;
    }
    changed |= DragOptionalFloat("Override Width", kite_water_width_ptr(value), 0.2f);
    changed |= DragOptionalFloat("Water Depth", kite_water_depth_ptr(value), 0.1f);
    changed |= DragOptionalFloat("Flow Speed", kite_water_flow_speed_ptr(value), 0.1f);
    changed |= DragOptionalFloat("Buoyancy Density", kite_water_buoyancy_ptr(value), 10.0f);
    changed |= DragOptionalFloat("Drag Coeff", kite_water_drag_ptr(value), 0.05f);
    changed |= DragOptionalFloat("Shoreline Blend Width", kite_water_shoreline_ptr(value), 0.1f);
    changed |= DragOptionalFloat("Surface Offset Y", kite_water_surface_offset_ptr(value), 0.05f);

    if (ViewportToolsSvc) {
        changed |= PickerField("Material", &kite_water_get_material, &kite_water_set_material, value, ".kiteasset");
        changed |= PickerField("Surface Tag", &kite_water_get_surface_tag, &kite_water_set_surface_tag, value, "");

        std::uint32_t wFlags = kite_water_get_flags(value);
        auto wBit = [&](const char* lbl, std::uint32_t bit) {
            if (!ViewportToolsSvc->Checkbox) return;
            std::uint8_t v = (wFlags & (1u << bit)) ? 1u : 0u;
            if (ViewportToolsSvc->Checkbox(ViewportToolsSvc->User, EditorOwner, lbl, &v)) {
                if (v) wFlags |= (1u << bit);
                else wFlags &= ~(1u << bit);
                kite_water_set_flags(value, wFlags);
                changed = true;
            }
        };
        wBit("Enable Sensor", 0u);
        wBit("Export Nav Water", 1u);
    }

    if (changed || (EditorSvc->Button && EditorSvc->Button(EditorSvc->User, "Rebuild Water Ribbon"))) {
        kite_water_rebuild_now(value);
    }
}

void DrawScatterInspector(void*, Kite::SDK::EntityRef entity, void* value) {
    if (!EditorSvc || !value) return;
    EditorSvc->Text(EditorSvc->User, "GPU-Instanced Spline Scatter");
    bool changed = false;

    std::uint64_t nextTarget = 0u;
    if (DrawTargetSplinePicker(entity.Scene, entity.Entity, true, kite_scatter_get_target_uuid(value), nextTarget)) {
        kite_scatter_set_target_uuid(value, nextTarget);
        changed = true;
    }

    if (ViewportToolsSvc && ViewportToolsSvc->Combo) {
        static const char* kScatterModes[] = {"AlongCurve", "ClosedAreaFill"};
        std::int32_t scMode = static_cast<std::int32_t>(kite_scatter_get_mode(value));
        if (ViewportToolsSvc->Combo(ViewportToolsSvc->User, EditorOwner, "Distribution Mode", &scMode, kScatterModes, 2u)) {
            kite_scatter_set_mode(value, static_cast<std::uint32_t>(std::clamp(scMode, 0, 1)));
            changed = true;
        }
    }

    changed |= DragOptionalFloat("Spacing (m)", kite_scatter_spacing_ptr(value), 0.1f);
    changed |= DragOptionalFloat("Area Density (per m2)", kite_scatter_density_ptr(value), 0.005f);
    changed |= DragOptionalFloat("Scale Min", kite_scatter_scale_min_ptr(value), 0.02f);
    changed |= DragOptionalFloat("Scale Max", kite_scatter_scale_max_ptr(value), 0.02f);
    changed |= DragOptionalFloat("Position Jitter", kite_scatter_jitter_ptr(value), 0.05f);
    changed |= DragOptionalFloat("Yaw Random (deg)", kite_scatter_yaw_random_ptr(value), 1.0f);
    changed |= DragOptionalFloat("Cull Distance (m)", kite_scatter_cull_dist_ptr(value), 2.0f);

    if (ViewportToolsSvc) {
        changed |= PickerField("Instance Mesh (.kiteasset)", &kite_scatter_get_mesh, &kite_scatter_set_mesh, value, ".kiteasset");
        changed |= PickerField("Material (.kiteasset)", &kite_scatter_get_material, &kite_scatter_set_material, value, ".kiteasset");

        std::uint32_t sFlags = kite_scatter_get_flags(value);
        auto sBit = [&](const char* lbl, std::uint32_t bit) {
            if (!ViewportToolsSvc->Checkbox) return;
            std::uint8_t v = (sFlags & (1u << bit)) ? 1u : 0u;
            if (ViewportToolsSvc->Checkbox(ViewportToolsSvc->User, EditorOwner, lbl, &v)) {
                if (v) sFlags |= (1u << bit);
                else sFlags &= ~(1u << bit);
                kite_scatter_set_flags(value, sFlags);
                changed = true;
            }
        };
        sBit("Align To Spline", 0u);
        sBit("Snap To Terrain", 1u);
        sBit("Visible", 2u);
    }

    char countBuf[64]{};
    std::snprintf(countBuf, sizeof(countBuf), "Active Instances: %u", kite_scatter_get_instance_count(value));
    EditorSvc->Text(EditorSvc->User, countBuf);

    if (EditorSvc->Button && EditorSvc->Button(EditorSvc->User, "Reseed Scatter")) {
        if (std::uint32_t* seed = kite_scatter_seed_ptr(value)) {
            *seed = (*seed * 1664525u + 1013904223u);
            changed = true;
        }
    }
    if (changed || (EditorSvc->Button && EditorSvc->Button(EditorSvc->User, "Rebuild Scatter Batch"))) {
        kite_scatter_rebuild_now(value);
    }
}

} // namespace KiteSpline::Editor
