# Milestone 57 — Control Rig 2.0 Plan

- **Status:** Completed & Verified (`16/16` checkpoints — Waves 1–4, Phase `86.0`–`86.3`; [Scorecard](../../reviews/M57_CONTROL_RIG_SCORECARD.md) · [Closure Report](../../reviews/M57_CLOSURE_REPORT.md)).
- **Architecture Specification:** [`ARCHITECTURE.md`](ARCHITECTURE.md).
- **Execution Structure:** **4 Release Waves / 8 Batches (`M57-A0`..`M57-D1`) / 16 Atomic Checkpoints (`M57-A0.1`..`M57-D1.2`)**.
- **Watchdog Governance:** Wrap every multi-second build/test command with `python scripts/run_with_watchdog.py --inactivity-timeout 120 -- ...`; use `-j 8` for builds & pure-CPU CTest (`-L cpu -j 8`).

---

## Wave 1 — Core Runtime & `RigGraph` Schema v2 (`M57-A0.1`..`M57-A1.2`)

- [x] **M57-A0.1 (`C57-01`)** — `RigGraph` v2 Controls, Nulls, Limits, PosePresets & Dual-Solve schema + backward-compatible v1/v2 DSL codec (`RigGraph.hpp`, `RigGraphAssetCodec.cpp`, `RigGraphCompiler.cpp` `Validate()`).
- [x] **M57-A0.2 (`C57-02`)** — Compile `ForwardOps`/`BackwardOps`, add opcodes `GetControl`, `SetControl`, `SpaceSwitch`, `TransformMul`, `TransformInverse`, `FullBodyIK`, `RigControlStateBuffer`, `RigGraphVM::ExecuteBackward()`, `RigGraphVM::ComputeControlWorldTransforms()`, and `KTDC RIGG` v1/v2 serialization.
- [x] **M57-A1.1 (`C57-03`)** — Zero-alloc runtime control bridge through `PoseEvalContext`, `PoseVMExecutor`, `AnimatorComponent`, `SceneAnimationSystem`, and `ScriptableEntity` (`SetRigControlTransform`, `SetRigControlFloat`, `ResetRigControl`, `ResetAllRigControls`).
- [x] **M57-A1.2 (`C57-04`)** — Bump `RigGraphCooker` to `ProducerSchemaVersion = 2u` (`KiteRigGraphCookV2`) and add `KiteM57ControlRigRuntimeTests` (v1/v2 round-trip, opcodes, limits, FBIK, BackwardSolve, cooker, ScriptableEntity bridge, zero-alloc check).

## Wave 2 — 2D Node Graph Canvas & Rig Hierarchy UI (`M57-B0.1`..`M57-B1.2`)

- [x] **M57-B0.1 (`C57-05`)** — Add pure-CPU `RigGraphEditorDocument` (bounded Undo/Redo + coalesced transactions) and live `UpdateRigGraphPreviewPose()` bridge in `AnimationStudioPanel`.
- [x] **M57-B0.2 (`C57-06`)** — Implement `AnimationRigHierarchyView.cpp` (Bones / Controls / Null Spaces tree, search, *+ Control from Bone*, *+ Null*, *Mirror L/R*, Delete).
- [x] **M57-B1.1 (`C57-07`)** — Implement `AnimationRigGraphCanvas.cpp` using `NodeCanvasWidget` with typed colored pins, Forward/Backward Solve tabs, wire connect/disconnect, cycle rejection, and wire-drop create popup.
- [x] **M57-B1.2 (`C57-08`)** — Implement full opcode & control property inspectors (incl. live test sliders), compile error node badges, and `KiteM57ControlRigUITests` (Wave 2 UI model checks).

## Wave 3 — Interactive 3D Viewport Control Gizmos & Pose Tools (`M57-C0.1`..`M57-C1.2`)

- [x] **M57-C0.1 (`C57-09`)** — Implement `AnimationRigViewportGizmos.cpp` rendering 3D wireframe control shapes (`Circle`, `Box`, `Sphere`, `Diamond`, `Arrow`) with hover/selected highlights.
- [x] **M57-C0.2 (`C57-10`)** — Add CPU ray-picking (`PickPreviewControlAtNormalized` / `PickAndSelectPreviewControlAtNormalized`) with viewport hover & click selection.
- [x] **M57-C1.1 (`C57-11`)** — Integrate `ImGuizmo` 3D manipulation (`W`/`E`/`R`, `X` Local/World), `ApplyControlWorldEdit()` with limit clamping, orbit suppression, and coalesced Control Pose Undo/Redo.
- [x] **M57-C1.2 (`C57-12`)** — Add Pose Tools (`Reset`, `Mirror L/R`, `Copy/Paste`, named `PosePresets` in v2 schema) and expand `KiteM57ControlRigUITests` for Wave 3.

## Wave 4 — Timeline Keyframing, Backward Solve, Clip Baking & Closure (`M57-D0.1`..`M57-D1.2`)

- [x] **M57-D0.1 (`C57-13`)** — Add pure-CPU `RigGraphSequence` (`RigControlTrack` keyframes + Linear/Stepped/CubicSpline evaluation) and timeline Auto-Key workflow in `AnimationStudioPanel`.
- [x] **M57-D0.2 (`C57-14`)** — Implement `RigGraphBackwardSolver::SolveFromClip()` (`AnimationClip` → `RigGraphSequence`) and `ImportClipToControlRig()` UI action.
- [x] **M57-D1.1 (`C57-15`)** — Implement `RigGraphClipBaker::BakeToClip()` (`ForwardSolve` → `AnimationClipDefinition` with linear key reduction) and `BakeRigSequenceToClip()` UI action.
- [x] **M57-D1.2 (`C57-16`)** — Add `AssetLinter` rules **`A009`–`A010`**, `KiteM57ControlRigBakingAndLinterTests` (end-to-end round-trip, linter, 500-actor Release crowd regression), run Debug/Release verification + `check_architecture.py`, and publish `M57_CONTROL_RIG_SCORECARD.md` & `M57_CLOSURE_REPORT.md`.

---

## Verification Matrix

| Gate | Command / Evidence | Status |
|---|---|---|
| Build & CPU CTest (`Debug`) | `KiteM55*` + `KiteM57*` under `run_with_watchdog.py` (`8/8`, `3.23 sec` real) | PASS |
| Build & CPU CTest (`Release`) | `KiteM55*` + `KiteM57*` under `run_with_watchdog.py` (`8/8`, `0.69 sec` real) | PASS |
| `500`-Actor Crowd Benchmark (`Release`) | `KiteM57ControlRigBakingAndLinterTests.exe --actors 500 --frames 30` (`0.574403 ms/frame < 2.0 ms/frame`) | PASS |
| Architecture Check | `python scripts/check_architecture.py --root .` (`1506` files, `37` CMake files, `0` violations) | PASS |
| Interactive Desktop GUI Walkthrough | Live mouse/keyboard inspection in `KiteEditor` window | `NOT RUN` (headless environment) |
