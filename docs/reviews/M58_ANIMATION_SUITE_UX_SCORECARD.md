# Milestone 58 — Animation Suite UX Scorecard

- **Date:** 2026-12-21
- **Milestone:** Milestone 58 (`Phase 87.0`–`87.3`) — Animation Studio UX Overhaul, Control Rig Studio & Retarget Tool
- **Scope:** Pure Editor UI/UX & workspace routing refactor (`Editor/UI`, `Editor/src`, `Tests`). Zero runtime rendering, `PoseVM`, `RigGraphVM`, `.kiteasset`, `KTDC`, or `KiteRuntime` changes.

## 1. Before vs. After UX Comparison

| UX Dimension | Before (M57 Monolithic Panel) | After (M58 Three-Studio Suite) | Result |
| :--- | :--- | :--- | :---: |
| **Top-level mode count** | 6 modes (`Rig`, `Clip`, `Controller`, `Retarget`, `Montage`, `RigGraph`) crammed into one toolbar | 3 everyday modes inside Animation Studio (`Skeleton`, `Animations`, `Animator`) + 2 dedicated workspaces (`Control Rig`, `Retarget`) | Improved |
| **Asset discovery** | No inline browser; switching mode silently created phantom empty `NewClip` / `NewController` docs | Collapsible left Character Asset Browser (`Meshes`, `Clips`, `Montages`, `Controllers`) with search, single-click instant preview, double-click edit, drag-drop Clip-to-Animator, and *Related Tools* launchers | Improved |
| **Document honesty** | Ambiguous `Save` button active even when inspecting read-only Skeleton | Explicit `<Skeleton> / <ActiveFile>` breadcrumb, asset-type pill (`Read-Only` / `Clip` / `Montage` / `Controller`), disabled `Save`/`Undo`/`Redo` when no editable doc is open | Improved |
| **Skeleton readability & posing** | All auxiliary bones (`ik_*`, `vb_*`, `twist_*`, `FBX_Node_*`) shown together; read-only viewport | `Main Bones` default filter vs `All`, interactive FK `ImGuizmo` skinning test pose with Reset buttons, live in-place clip preview | Improved |
| **Direct keyframing & onboarding** | Dropdown-only bone selection; blank canvas on open | Direct `K` / `Auto-Key` keyframing from 3D viewport FK gizmo; Guided Empty States for `Animations`, `Animator` (`Locomotion Starter: Idle <-> Walk <-> Run`), and `Control Rig` (`Starter Humanoid IK Rig`) | Improved |
| **Control Rig authoring** | Buried inside `AnimationStudioPanel` tab with Inspector-only sequence controls | Dedicated 4-pane `ControlRigStudioPanel` atop `SkeletalPreviewViewport` with `+ 2-Bone IK` & `+ Aim` wizards, switchable `Rig Graph` / `Control Timeline` drawer, diamond keyframes, Backward Solve clip import, and 1-click *Bake & Open in Animation Studio* | Improved |
| **Retarget workflow** | Dense 4-tab side panel sharing `AnimationStudioPanel` state and secondary preview plumbing | Guided 3-step `RetargetToolPanel` (`1. Source & Target` -> `2. Map & Align` -> `3. Preview & Bake`) with 2 synced `SkeletalPreviewViewport`s, readiness badges, 1-click Auto-Map, chain-grouped Green/Amber/Red coverage table, dual-viewport hover highlight, T/A-Pose FK gizmo, Single & **Batch Bake Multiple Clips** | Improved |
| **Shared preview host** | Duplicated 1,843-line `AnimationStudioPreview.cpp` | Reusable `SkeletalPreviewViewport` (`496`L) + `SkeletalPreviewOverlay` (`888`L) shared across all 3 studios | Improved |
| **Montage tab routing** | `AnimationMontage` missing from `FindCompatibleAnimationTab` and `HasOpenAssetPath()` | Fixed and covered by `KiteM58AnimationStudioSuiteTests` | Fixed |

## 2. Translation Unit (TU) Size Audit (`<= 1,000` Lines Target)

| File | Lines | Status |
| :--- | ---: | :---: |
| `Editor/UI/src/SkeletalPreviewViewport.cpp` | 496 | PASS |
| `Editor/UI/src/SkeletalPreviewOverlay.cpp` | 888 | PASS |
| `Editor/UI/src/AnimationAssetShelfView.cpp` | 278 | PASS |
| `Editor/UI/src/AnimationStudioGuidanceViews.cpp` | 394 | PASS |
| `Editor/UI/src/AnimationStudioState.cpp` | 736 | PASS |
| `Editor/UI/src/AnimationStudioPreview.cpp` | 797 | PASS |
| `Editor/UI/src/AnimationStudioPreviewOverlay.cpp` | 680 | PASS |
| `Editor/UI/src/ControlRigStudioPanel.cpp` | 796 | PASS |
| `Editor/UI/src/ControlRigHierarchyView.cpp` | 598 | PASS |
| `Editor/UI/src/ControlRigViewportGizmos.cpp` | 685 | PASS |
| `Editor/UI/src/ControlRigGraphCanvas.cpp` | 428 | PASS |
| `Editor/UI/src/ControlRigInspectorView.cpp` | 416 | PASS |
| `Editor/UI/src/ControlRigSequenceTimeline.cpp` | 189 | PASS |
| `Editor/UI/src/RetargetToolPanel.cpp` | 698 | PASS |
| `Editor/UI/src/RetargetStepSetupView.cpp` | 138 | PASS |
| `Editor/UI/src/RetargetStepMappingView.cpp` | 362 | PASS |
| `Editor/UI/src/RetargetStepBakeView.cpp` | 356 | PASS |

**Retired legacy files removed (`5` files deleted):** `AnimationRigHierarchyView.cpp`, `AnimationRigGraphCanvas.cpp`, `AnimationRigViewportGizmos.cpp`, `AnimationRigGraphView.cpp`, `AnimationRetargetView.cpp`.

## 3. Verification Summary

| Gate | Status | Observed Evidence |
| :--- | :---: | :--- |
| Debug Build & CPU CTest (`M56`, `M57`, `M58`, `M55`, `M38`) | PASS | `5/5` passed at `538a1550` (`5.54s`); updated `KiteM58AnimationStudioSuiteTests` passed (`0.32s`) |
| Release Build (`9` targets) | PASS | `KiteEditorUI`, `KiteEditor`, `M58`, `M57`, `M56`, `M55`, `M38`, `KiteM38MorphTargetsTests`, `KiteM38DQSAndLocomotionWarpingTests` (`101.94s`) |
| Release CPU CTest (`5` suites) | PASS | `M56` `0.06s`, `M57` `0.08s`, `M58` `0.16s`, `M55` `0.61s`, `M38` `0.72s` (`0.74s` real) |
| Release Animation GPU CTest (`2` suites, D3D12 + Vulkan 1.3) | PASS | `KiteM38MorphTargetsTests_GPU` (`13.19s`), `KiteM38DQSAndLocomotionWarpingTests_GPU` (`8.56s`) |
| Architecture Check | PASS | `python scripts/check_architecture.py --root .` (`1519` files, `37` CMake files, `0` violations) |
| Editor UI Color Audit | PASS | `python scripts/audit_editor_ui_colors.py` (`0` unexplained literals; `13` allowlisted files, `149` documented hits) |
| Interactive Desktop GUI Walkthrough | NOT RUN | Automated headless/unit verification executed; manual mouse/keyboard inspection across live `KiteEditor` windows not performed |
