# Milestone 59 — Animator Architecture 3.5 Plan

- **Status:** Completed & Verified (`16/16` checkpoints — `Phase 88.0`–`88.3`, `4` Release Waves / `8` Batches `M59-A0`..`M59-D1` / `16` Atomic Checkpoints `M59-A0.1`..`M59-D1.2`; interactive desktop GUI walkthrough `NOT RUN`).
- **Architecture Specification:** [`ARCHITECTURE.md`](ARCHITECTURE.md).
- **Execution Structure:** **4 Release Waves / 8 Batches / 16 Atomic Checkpoints**, spanning additive schema/compiler flattening (`Engine/Animation`), `AssetLinter` diagnostics (`Engine/Cooker`), visual authoring UI (`Editor/UI`), and unit/integration verification (`Tests`). Zero runtime `PoseVM` opcode overhead and zero `RHI`/`Scene`/`imgui` leakage into `Engine/Animation`.
- **Watchdog Governance:** Wrap every multi-second build/test command with `python scripts/run_with_watchdog.py --inactivity-timeout 120 -- ...`; use `-j 8` for builds and pure-CPU CTest (`-L cpu -j 8`), and `-j 1` for GPU tests (`-L gpu -j 1`).

---

## Wave 1 — `State Alias` & `Conduit` Schema, Compiler Flattening & Editor UI (`M59-A0.1`..`M59-A1.2`)

- [x] **M59-A0.1 (`C59-01`)** — Extend `Engine/Animation/include/Kite/AnimationDefinition.hpp` and `Engine/Animation/src/AnimationAssetCodec.cpp` with `StateAliasDefinition` and `ConduitDefinition` (backward-compatible `.kiteasset` DSL encode/decode, validation, `ComputeSemanticHash`), and add undoable CRUD operations in `AnimatorEditorDocument`.
- [x] **M59-A0.2 (`C59-02`)** — Implement deterministic **`State Alias` expansion** (member-state fan-out, duplicate/self-transition guards) and **`Conduit` path contraction** (zero-frame AND-merged `ConditionGroups` + Conduit-only cycle rejection) in `Engine/Animation/src/ControllerCompiler.cpp`, emitting `SourceTransitionId` / `SourceAliasId` debug metadata for live UI tracing.
- [x] **M59-A1.1 (`C59-03`)** — Render distinct `[Alias]` and `[Conduit]` node styles on Animator's FSM `NodeCanvasWidget`, expose both in the right-click / wire-drop creation catalog, and add Alias member-state checklist & Conduit gate Inspector panels in `Editor/UI/src/AnimationControllerGraphView.cpp`.
- [x] **M59-A1.2 (`C59-04`)** — Add Wave 1 checks to `KiteM59AnimatorArchitectureTests` covering `.kiteasset` round-trip, Alias expansion parity, multi-hop Conduit contraction, Conduit cycle rejection, and zero-alloc PoseVM runtime execution.

## Wave 2 — Hierarchical `Sub-State Machine` & Breadcrumb Navigation (`M59-B0.1`..`M59-B1.2`)

- [x] **M59-B0.1 (`C59-05`)** — Add `SubStateMachineDefinition` (`Id`, `Name`, `ParentSubMachineId`, `EntryStateId`, `GraphPosition`) and `ParentSubMachineId` scope links on `StateDefinition`, `StateAliasDefinition`, and `ConduitDefinition` across `AnimationDefinition.hpp`, `AnimationAssetCodec.cpp`, and `AnimatorEditorDocument` (with Entry/Exit proxy support).
- [x] **M59-B0.2 (`C59-06`)** — Implement hierarchical Sub-State Machine flattening in `ControllerCompiler.cpp` (recursive Entry resolution, Exit-to-parent fan-out, scoped `Any State` transitions, parent cycle rejection, and `CompiledState::HierarchyPath` emission such as `"Root / Locomotion / Standing"`).
- [x] **M59-B1.1 (`C59-07`)** — Add the FSM **Breadcrumb Navigation** bar (`Root / Locomotion / ...`), double-click drill-down into Sub-State Machine nodes, Entry/Exit proxy nodes, and context-menu actions (`Group Selection into Sub-State Machine`, `Move to Parent Scope`) in `Editor/UI/src/AnimationControllerGraphView.cpp` and `AnimationControllerModel.cpp`.
- [x] **M59-B1.2 (`C59-08`)** — Add Wave 2 unit tests covering multi-level nesting (`>= 3` levels), recursive Entry/Exit transitions, scoped `Any State`, invalid hierarchy rejection, and Editor grouping/breadcrumb Undo/Redo.

## Wave 3 — Visual `PoseVM / AnimGraph` Canvas (`M59-C0.1`..`M59-C1.2`)

- [x] **M59-C0.1 (`C59-09`)** — Add a **`State Machine | Pose Graph`** sub-mode switcher inside Animator's center pane and implement `BuildPoseGraphCanvasModel()` over `AnimatorControllerDefinition::PoseGraphNodes` / `PoseGraphLinks` with typed `Pose` pins, a `Root StateMachine` source node, and an `OutputPose` sink node (reusing `NodeCanvasWidget` with `StateMachineEdgeRouting = false`).
- [x] **M59-C0.2 (`C59-10`)** — Wire full interactive `Pose Graph` authoring callbacks (`OnCreateNode` catalog for all 14+ PoseVM op types, `CanConnect`/`OnConnect` typed `Pose` link validation + DAG cycle guard, `OnMoveNodes`, `OnDeleteSelected`, `OnDisconnectWire`, and Inspector property editing).
- [x] **M59-C1.1 (`C59-11`)** — Upgrade `ControllerCompiler.cpp` to compile explicit `PoseGraphLinks` DAG topology (falling back to legacy sequential `PoseGraphNodes` order when `PoseGraphLinks` is empty) and display live per-node active/pruned badges during Preview.
- [x] **M59-C1.2 (`C59-12`)** — Add Wave 3 unit tests covering visual `PoseGraph` compilation, DAG cycle rejection, `SaveCachedPose`/`UseCachedPose` round-trip, and live node telemetry diagnostics.

## Wave 4 — Live Breadcrumb Tracing, Linter `A011`–`A014`, Sample & Closure (`M59-D0.1`..`M59-D1.2`)

- [x] **M59-D0.1 (`C59-13`)** — Wire live execution tracing across nested Breadcrumbs (highlighting active Sub-State Machine containers, active Alias/Conduit source paths, and live `"Root / InAir / FallLoop"` readout inside `Live Runtime`).
- [x] **M59-D0.2 (`C59-14`)** — Implement `AssetLinter` diagnostics `A011` (empty/dangling State Alias), `A012` (dead-end/cyclic Conduit), `A013` (Sub-State Machine missing EntryState / cyclic parent), and `A014` (PoseVM cycle / disconnected `OutputPose`) in `Engine/Cooker` (preserving M57's `A009`/`A010`), surfacing inline warning/error badges on canvas nodes.
- [x] **M59-D1.1 (`C59-15`)** — Audit new `.cpp` files (`ControllerHierarchyFlattener.cpp`: `400` lines, `AnimationPoseGraphView.cpp`: `673` lines, both `<= 1,000`; pre-existing large TUs noted transparently in closure report), run `python scripts/check_architecture.py` and `python scripts/audit_editor_ui_colors.py`, and author `Samples/LyraAniGym/Content/characters/Lyra_Manny/Lyra_Manny_Hierarchical_Showcase.kiteasset` combining `State Alias` + `Conduit` + `Sub-State Machine` + visual `PoseGraph`.
- [x] **M59-D1.2 (`C59-16`)** — Run Debug & Release builds (`-j 8`), pure-CPU CTest (`-L cpu -j 8`, `14/14` PASS in both Debug & Release), Animation GPU tests (`-j 1`, `3/3` PASS), verify `500`-actor crowd runtime parity (`0.9134x` vs. flat baseline), and publish `docs/reviews/M59_ANIMATOR_ARCHITECTURE_SCORECARD.md` and `docs/reviews/M59_CLOSURE_REPORT.md`.

---

## Verification Matrix

| Gate | Command / Evidence | Status |
| :--- | :--- | :---: |
| Build & CPU CTest (`Debug`) | `cmake --build build --config Debug ... -j 8` & `ctest -C Debug -R "^(KiteM59\|KiteM58\|KiteM57\|KiteM55\|KiteM38).*Tests$" -E "_GPU" -L cpu -j 8` (`14/14` PASS, `68.50 s` real) | PASS |
| Build & CPU CTest (`Release`) | `cmake --build build --config Release ... -j 8` & `ctest -C Release -R "^(KiteM59\|KiteM58\|KiteM57\|KiteM55\|KiteM38).*Tests$" -E "_GPU" -L cpu -j 8` (`14/14` PASS; `M59` `5.84 s`) | PASS |
| Animation GPU CTest (`Release`) | `ctest -C Release -R "^(KiteM29CCompressionAndVertex48BTests\|KiteM38MorphTargetsTests_GPU\|KiteM38DQSAndLocomotionWarpingTests_GPU)$" -j 1` (`3/3` PASS, `16.80 s` total) | PASS |
| Crowd Parity Benchmark (`500` actors × `60` frames) | `KiteM59AnimatorArchitectureTests.exe --actors 500 --frames 60`: `flat=18.2772 ms`, `m59_flattened=16.6944 ms`, `ratio=0.9134x` (identical PoseVM op count) | PASS |
| Architecture & Style Audit | `python scripts/check_architecture.py` (`1526` files, `37` CMake, `0` violations) & `python scripts/audit_editor_ui_colors.py` (`0` unexplained literals) | PASS |
| TU Size Audit | New M59 TUs `<= 1,000` lines (`ControllerHierarchyFlattener.cpp`: `400`, `AnimationPoseGraphView.cpp`: `673`); pre-existing large TUs noted in Closure Report | PASS (new TUs) |
| Interactive Desktop GUI Walkthrough | Live authoring of Alias, Conduit, Sub-State Machine & Pose Graph in `KiteEditor` | NOT RUN |
