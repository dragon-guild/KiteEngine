# Milestone 58 — Animation Studio UX Overhaul, Control Rig Studio & Retarget Tool Plan

- **Status:** Completed & Verified (`16/16` checkpoints — `Phase 87.0`–`87.3`, `4` Release Waves / `8` Batches `M58-A0`..`M58-D1` / `16` Atomic Checkpoints `M58-A0.1`..`M58-D1.2`; interactive desktop GUI walkthrough `NOT RUN`; see [`M58_ANIMATION_SUITE_UX_SCORECARD.md`](../../reviews/M58_ANIMATION_SUITE_UX_SCORECARD.md) and [`M58_CLOSURE_REPORT.md`](../../reviews/M58_CLOSURE_REPORT.md)).
- **Architecture Specification:** [`ARCHITECTURE.md`](ARCHITECTURE.md).
- **Execution Structure:** **4 Release Waves / 8 Batches / 16 Atomic Checkpoints**, strictly scoped to Editor UI/UX & workspace routing (`Editor/UI`, `Editor/src`, `Tests`). Zero runtime, schema, `KTDC`, or `KiteRuntime` changes.
- **Watchdog Governance:** Wrap every multi-second build/test command with `python scripts/run_with_watchdog.py --inactivity-timeout 120 -- ...`; use `-j 8` for builds and pure-CPU CTest (`-L cpu -j 8`), and `-j 1` for GPU tests (`-L gpu -j 1`).

---

## Wave 1 — Shared `SkeletalPreviewViewport` & Multi-Studio Workspace Routing (`M58-A0.1`..`M58-A1.2`)

- [x] **M58-A0.1 (`C58-01`)** — Extract `SkeletalPreviewViewport` (`Editor/UI/include/Kite/SkeletalPreviewViewport.hpp`, `Editor/UI/src/SkeletalPreviewViewport.cpp`, `Editor/UI/src/SkeletalPreviewOverlay.cpp`, each `<= 1,000` lines) from `AnimationStudioPreview.cpp`, owning the isolated preview `Scene`, `RHIViewportDescriptor`, headless `RHIViewTargets`, orbit/pan/zoom/focus camera with camera-sync API, lighting sync, pedestal, mesh/skeleton binding, morph target weights, socket prop preview, `Octahedral`/`Stick`/`Wire` bone overlays, and CPU bone picking.
- [x] **M58-A0.2 (`C58-02`)** — Add interactive FK Bone Pose Override buffer and `ImGuizmo` pose manipulation (`W`/`E` Translate/Rotate, orbit suppression, `ResetBoneOverride`, `ResetAllBoneOverrides`, commit callback) plus extensible `RenderDebugLine` overlay callbacks on `SkeletalPreviewViewport`.
- [x] **M58-A1.1 (`C58-03`)** — Expand `EditorLayer::WorkspaceTabKind` with `ControlRig` and `Retarget` across `Editor/src/EditorLayer.hpp`, `Editor/src/Services/EditorWorkspaceTabs.cpp`, `Editor/src/PluginWorkflow.cpp` (distinct document guards & routing), `Editor/src/Services/EditorMenuBar.cpp`, `Editor/UI/src/ContentBrowserActions.cpp`, `Editor/UI/src/AssetInspector.cpp`, and `Editor/src/VisualCapture.cpp`; fix the existing `AnimationMontage` routing omission in `FindCompatibleAnimationTab` and `AnimationStudioPanel::HasOpenAssetPath()`.
- [x] **M58-A1.2 (`C58-04`)** — Add `ControlRigStudioPanel` and `RetargetToolPanel` shell scaffolds to `Editor/UI/CMakeLists.txt`, wire `TickBackground()` to release inactive offscreen/secondary preview GPU targets, and add Wave 1 routing & `SkeletalPreviewViewport` unit checks.

## Wave 2 — Animation Studio UX Overhaul: 3 Modes, Asset Shelf & Guided Authoring (`M58-B0.1`..`M58-B1.2`)

- [x] **M58-B0.1 (`C58-05`)** — Slim `AnimationStudioPanel` to 3 primary modes (`Skeleton`, `Animations`, `Animator`), remove silent `NewClip` / `NewController` auto-creation on tab open, and update the top toolbar with explicit `<Skeleton> / <ActiveFile>` breadcrumb, asset-type pill (`Read-Only` / `Clip` / `Montage` / `Controller`), and contextual Undo/Redo/Save enablement matching the active editable document.
- [x] **M58-B0.2 (`C58-06`)** — Implement collapsible left **Character Asset Browser** (`Editor/UI/src/AnimationAssetShelfView.cpp`) displaying discovered compatible `SkeletalMesh`, `AnimationClip`, `AnimationMontage`, and `AnimatorController` assets with live search, `+ New` actions, single-click instant viewport preview, double-click edit routing, drag-drop Clip-to-Animator support, and bottom *Related Tools* launchers to **Control Rig Studio** and **Retarget Tool**.
- [x] **M58-B1.1 (`C58-07`)** — Upgrade **`Skeleton`** mode (`Main Bones` default filter hiding `ik_*`/`vb_*`/`twist_*`/`FBX_Node_*` vs. `All (N)`, interactive FK `ImGuizmo` skinning test pose with Reset buttons, live clip preview while inspecting sockets/morphs) and unify **`Animations`** mode (Guided Empty State Start Card listing compatible Clips/Montages + `+ New Clip` / `+ New Montage` / `Import Motion`; Clip Dope Sheet/Curves with direct viewport FK keyframing via `K` / `Auto-Key`; Montage editor with Slot selector, visual Section blocks, draggable NotifyState bars, and Motion Warp windows).
- [x] **M58-B1.2 (`C58-08`)** — Upgrade **`Animator`** mode with a Guided Empty State offering `Blank Controller` and `Locomotion Starter (Idle ↔ Walk ↔ Run)` templates, drag-drop Clip-to-State node creation from the Asset Shelf, and live interactive Parameter Controls docked beneath the preview viewport alongside Pose VM Telemetry.

## Wave 3 — Dedicated Control Rig Studio Extraction & Authoring Polish (`M58-C0.1`..`M58-C1.2`)

- [x] **M58-C0.1 (`C58-09`)** — Migrate M57 Control Rig state (`RigGraphEditorDocument`, `RigControlStateBuffer`, `RigGraphSequence`, pose undo/clipboard) into `ControlRigStudioPanel` (`Editor/UI/include/Kite/ControlRigStudioPanel.hpp`, `Editor/UI/src/ControlRigStudioPanel.cpp`) built atop `SkeletalPreviewViewport` with a dedicated 4-pane layout and Guided Empty State (Target Skeleton picker, existing `.riggraph` list, `+ Blank Control Rig`, `+ Starter Humanoid IK Rig`).
- [x] **M58-C0.2 (`C58-10`)** — Migrate and refine `ControlRigHierarchyView.cpp` (from `AnimationRigHierarchyView.cpp`, adding quick `+ Two-Bone IK Chain` and `+ Aim/Look-At` wizards) and `ControlRigViewportGizmos.cpp` (from `AnimationRigViewportGizmos.cpp`, preserving 3D wireframe shapes, CPU ray-picking, `ImGuizmo` `W`/`E`/`R`/`X`, and Pose Tools bar).
- [x] **M58-C1.1 (`C58-11`)** — Migrate `ControlRigGraphCanvas.cpp` (from `AnimationRigGraphCanvas.cpp`) and `ControlRigInspectorView.cpp` (from `AnimationRigGraphView.cpp`), and implement the switchable bottom **`ControlRigSequenceTimeline.cpp`** drawer (`Rig Graph` / `Control Timeline` tabs, `Auto-Key`, `Import Clip via Backward Solve`, and 1-click *Bake to Clip & Open in Animation Studio*).
- [x] **M58-C1.2 (`C58-12`)** — Migrate `Tests/src/Test_M57ControlRigUI.cpp` (`KiteM57ControlRigUITests`) to target `ControlRigStudioPanel`, remove retired `RigGraph` members/methods from `AnimationStudioPanel`, and verify full Control Rig Debug & Release parity.

## Wave 4 — Dedicated 3-Step Retarget Tool, Batch Bake, Hygiene & Closure (`M58-D0.1`..`M58-D1.2`)

- [x] **M58-D0.1 (`C58-13`)** — Migrate `RetargetEditorDocument` and dual synced `SkeletalPreviewViewport` hosting into `RetargetToolPanel` (`Editor/UI/include/Kite/RetargetToolPanel.hpp`, `Editor/UI/src/RetargetToolPanel.cpp`) with top 3-step Stepper (`1. Source & Target` → `2. Map & Align` → `3. Preview & Bake`), symmetric Source/Target setup (`Editor/UI/src/RetargetStepSetupView.cpp`), synced camera/playback transport bar, and Live Runtime Retarget toggle.
- [x] **M58-D0.2 (`C58-14`)** — Implement `Editor/UI/src/RetargetStepMappingView.cpp` (1-click Auto-Map, chain-grouped mapping table with semantic Green/Amber/Red coverage indicators, dual-viewport hover bone highlighting, and interactive T-Pose/A-Pose Reference Pose alignment gizmo) and `Editor/UI/src/RetargetStepBakeView.cpp` (Diagnostics checklist, Single Clip Bake, **Batch Bake Multiple Clips** with per-clip status summary, and *Open Baked Clip in Animation Studio*).
- [x] **M58-D1.1 (`C58-15`)** — Remove retired `Retarget` and separate `Montage`-mode state from `AnimationStudioPanel`, audit every `.cpp` file across `SkeletalPreviewViewport`, `AnimationStudio`, `ControlRigStudio`, and `RetargetTool` (`<= 1,000` lines/TU), and run `python scripts/audit_editor_ui_colors.py` (`0` unexplained color literals).
- [x] **M58-D1.2 (`C58-16`)** — Add `KiteM58AnimationStudioSuiteTests` covering Asset Shelf discovery, `Skeleton`/`Animations`/`Animator` empty states & starter templates, FK pose override/keyframing, Control Rig wizard/baking handoff, Retarget 3-step state & batch bake, and tab routing; run Debug & Release builds (`-j 8`), CPU CTest (`-L cpu -j 8`), Animation GPU tests (`-L gpu -j 1`), and `python scripts/check_architecture.py --root .`; publish `docs/reviews/M58_ANIMATION_SUITE_UX_SCORECARD.md` and `docs/reviews/M58_CLOSURE_REPORT.md`.

---

## Verification Matrix

| Gate | Command / Evidence | Status |
| :--- | :--- | :---: |
| Build & CPU CTest (`Debug`) | `cmake --build build --config Debug ... -j 8` & `ctest -C Debug -L cpu -j 8` (`M56`/`M57`/`M58`/`M55`/`M38`) | PASS (`5/5` at `538a1550` in `5.54s`; updated `M58` `0.32s`) |
| Build & CPU CTest (`Release`) | `cmake --build build --config Release ... -j 8` (`9` targets, `101.94s`) & `ctest -C Release -L cpu -j 8` (`M56`/`M57`/`M58`/`M55`/`M38`) | PASS (`5/5`, `0.74s` real) |
| Animation GPU CTest (`Release`) | `ctest -C Release -R "^KiteM38MorphTargetsTests_GPU$"` (`13.19s`) & `^KiteM38DQSAndLocomotionWarpingTests_GPU$` (`8.56s`) `-V` (D3D12 + Vulkan 1.3) | PASS (`2/2`) |
| Architecture & Style Audit | `python scripts/check_architecture.py --root .` (`1519` files, `0` violations) & `python scripts/audit_editor_ui_colors.py` (`0` unexplained literals) | PASS |
| TU Size Check | All `17` new/migrated/split `.cpp` files across `SkeletalPreviewViewport`, `AnimationStudio`, `ControlRigStudio`, `RetargetTool` `<= 1,000` lines (max `888`L) | PASS |
| Interactive Desktop GUI Walkthrough | Live mouse/keyboard inspection across all 3 studios in `KiteEditor` | NOT RUN |
