# Milestone 58 — Closure Report

- **Milestone:** M58 — Animation Studio UX Overhaul, Control Rig Studio & Retarget Tool (`Phase 87.0`–`87.3`)
- **Date:** 2026-12-21
- **Status:** Completed & Verified (`16/16` checkpoints across 4 Release Waves; interactive desktop GUI walkthrough `NOT RUN`)
- **UX Scorecard:** [`M58_ANIMATION_SUITE_UX_SCORECARD.md`](M58_ANIMATION_SUITE_UX_SCORECARD.md)
- **Plan & Architecture:** [`PLAN.md`](../milestones/MILESTONE_58_ANIMATION_STUDIO_UX_AND_SUITE_SPLIT/PLAN.md) · [`ARCHITECTURE.md`](../milestones/MILESTONE_58_ANIMATION_STUDIO_UX_AND_SUITE_SPLIT/ARCHITECTURE.md)

## 1. Delivered Checkpoints (`16/16`)

| Commit | Checkpoint | Summary |
| :--- | :--- | :--- |
| `c6bc8a64` | Docs | Added M58 `ARCHITECTURE.md` and `PLAN.md`, updated `docs/milestones/README.md` and `ROADMAP.md`. |
| `992e90ff` | `M58-A0.1` (`C58-01`) | Extracted reusable `SkeletalPreviewViewport` + `SkeletalPreviewOverlay` (`496`L / `888`L). |
| `eacf8b11` | `M58-A0.2` (`C58-02`) | Added interactive FK bone pose overrides, `ImGuizmo` hook, and debug-line provider callback. |
| `855f9ae9` | `M58-A1.1` (`C58-03`) | Expanded `WorkspaceTabKind` with `ControlRig` and `Retarget`; fixed `AnimationMontage` routing. |
| `81777ba6` | `M58-A1.2` (`C58-04`) | Added `ControlRigStudioPanel` / `RetargetToolPanel` scaffolds & `KiteM58AnimationStudioSuiteTests`. |
| `6b09c80e` | `M58-B0.1` (`C58-05`) | Slimmed Animation Studio toolbar to 3 modes (`Skeleton \| Animations \| Animator`) with honest doc state. |
| `be443ed4` | `M58-B0.2` (`C58-06`) | Added collapsible Character Asset Browser (`AnimationAssetShelfView.cpp`) & in-place clip preview. |
| `becd6454` | `M58-B1.1` (`C58-07`) | Added `Main Bones` filter, FK `ImGuizmo` skinning test & direct `K`/Auto-Key keyframing, unified `Animations`. |
| `b9c61bcf` | `M58-B1.2` (`C58-08`) | Added `Animator` `Locomotion Starter` template & drag-drop Clip-to-State creation. |
| `ef7e6aa0` | `M58-C0.1` (`C58-09`) | Migrated core `ControlRigStudioPanel` state, Guided Empty State, Starter Humanoid IK template & 4-pane shell. |
| `c552ccd7` | `M58-C0.2` (`C58-10`) | Added `ControlRigHierarchyView.cpp` (`+ 2-Bone IK` / `+ Aim` wizards) & `ControlRigViewportGizmos.cpp`. |
| `05ac61c1` | `M58-C1.1` (`C58-11`) | Added `ControlRigGraphCanvas.cpp`, `ControlRigInspectorView.cpp`, and `ControlRigSequenceTimeline.cpp` drawer. |
| `64a22714` | `M58-C1.2` (`C58-12`) | Migrated M57/M55 Control Rig tests to `ControlRigStudioPanel` and deleted 4 retired `AnimationRig*.cpp` files. |
| `9b46b242` | `M58-D0.1` (`C58-13`) | Migrated `RetargetToolPanel` core, dual synced `SkeletalPreviewViewport`s & `RetargetStepSetupView.cpp`. |
| `282af965` | `M58-D0.2` (`C58-14`) | Added `RetargetStepMappingView.cpp` (Auto-Map, chain badges, hover highlight, T/A-Pose gizmo) & `RetargetStepBakeView.cpp` (Single + Batch Bake). |
| `538a1550` | `M58-D1.1` (`C58-15`) | Migrated M38 Retarget tests, deleted `AnimationRetargetView.cpp`, cleaned `AnimationStudioPanel` & `PluginWorkflow.cpp`, fixed 21 `IM_COL32` literals across `SkeletalPreviewOverlay.cpp` & `AnimationStudioPreviewOverlay.cpp`, split `AnimationStudioPreviewOverlay.cpp`. |
| *(this commit)* | `M58-D1.2` (`C58-16`) | Added `TestRetargetToolWizardAndBatchBake()`, ran Debug/Release builds + CPU/GPU tests + static audits, published closure reports. |

## 2. Observed Verification Results

- **Debug Build & CPU CTest (`538a1550`):**
  - `KiteEditorUI`, `KiteEditor`, `KiteM58AnimationStudioSuiteTests`, `KiteM57ControlRigUITests`, `KiteM56WorkspaceChromeTests`, `KiteM55ClosureAndShowcaseTests`, `KiteM38RuntimeRetargetAndMotionMatchTests` built cleanly (`15.84s` incremental link).
  - `5/5` Debug CPU CTest PASS (`5.54s` real): `KiteM56WorkspaceChromeTests` (`0.08s`), `KiteM57ControlRigUITests` (`0.11s`), `KiteM58AnimationStudioSuiteTests` (`0.23s`), `KiteM55ClosureAndShowcaseTests` (`2.76s`), `KiteM38RuntimeRetargetAndMotionMatchTests` (`5.41s`).
  - After adding `TestRetargetToolWizardAndBatchBake()`: Debug rebuild (`9.27s`) and `KiteM58AnimationStudioSuiteTests` PASS (`0.32s`).
- **Release Build (`9` targets):**
  - `python scripts/run_with_watchdog.py --inactivity-timeout 120 -- cmake --build build --config Release --target KiteEditorUI KiteEditor KiteM58AnimationStudioSuiteTests KiteM57ControlRigUITests KiteM56WorkspaceChromeTests KiteM55ClosureAndShowcaseTests KiteM38RuntimeRetargetAndMotionMatchTests KiteM38MorphTargetsTests KiteM38DQSAndLocomotionWarpingTests -j 8` -> **PASS** (`101.94s`).
- **Release CPU CTest (`5/5` PASS, `0.74s` real):**
  - `KiteM56WorkspaceChromeTests` (`0.06s`), `KiteM57ControlRigUITests` (`0.08s`), `KiteM58AnimationStudioSuiteTests` (`0.16s`), `KiteM55ClosureAndShowcaseTests` (`0.61s`), `KiteM38RuntimeRetargetAndMotionMatchTests` (`0.72s`).
- **Release Animation GPU CTest (`2/2` PASS, D3D12 + Vulkan 1.3, sequential `-j 1 -V`):**
  - `KiteM38MorphTargetsTests_GPU` -> **PASS** (`13.19s`; D3D12 & Vulkan Forward+, Shadow, Velocity, ObjectID & Compute CSR morph parity).
  - `KiteM38DQSAndLocomotionWarpingTests_GPU` -> **PASS** (`8.56s`; D3D12 & Vulkan DQS + Hybrid Compute & Forward+ parity).
  - *Note:* An initial non-verbose `-L gpu` invocation timed out at the 120s inactivity watchdog due to silent stdout buffering during PSO/SPIR-V compilation; re-running sequentially with `-V` streamed compilation output and passed cleanly.
- **Static & Hygiene Audits:**
  - `python scripts/check_architecture.py --root .` -> **PASS** (`Files scanned: 1519; CMake files: 37; KITE_ARCH_CHECK PASS`).
  - `python scripts/audit_editor_ui_colors.py` -> **PASS** (`0 unexplained literals; 13 allowlisted domain/gizmo files, 149 documented hits`).
  - TU size audit -> **PASS** (`17/17` new/migrated/split `.cpp` files `<= 1,000` lines; largest is `SkeletalPreviewOverlay.cpp` at `888` lines).
- **Interactive Desktop GUI Walkthrough:** **NOT RUN** (no live desktop session walkthrough performed).

## 3. Scope Integrity Confirmation

- Zero modifications under `Engine/Animation/`, `Engine/Renderer/`, `Engine/RHI/`, `.kiteasset` schema, `KTDC`, or `KiteRuntime`.
- `AnimationStudioPanel` retains `AddControllerPoseGraphNode` & `ExecuteRigGraph` support for Animator Controllers.
- All commits are strictly local on `main` (not pushed).
