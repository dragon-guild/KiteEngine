# Milestone 59 — Animator Architecture 3.5 Plan

- **Status:** In Progress (`12/16` checkpoints — `Phase 88.0`–`88.3`, `4` Release Waves / `8` Batches `M59-A0`..`M59-D1` / `16` Atomic Checkpoints `M59-A0.1`..`M59-D1.2`).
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

## Wave 4 — Live Breadcrumb Tracing, Linter `A009`–`A012`, Sample & Closure (`M59-D0.1`..`M59-D1.2`)

- [ ] **M59-D0.1 (`C59-13`)** — Wire live execution tracing across nested Breadcrumbs (highlighting active Sub-State Machine containers, active Alias/Conduit source paths, and live `"Root / InAir / FallLoop"` readout inside `Live Runtime`).
- [ ] **M59-D0.2 (`C59-14`)** — Implement `AssetLinter` diagnostics `A009` (empty/dangling State Alias), `A010` (dead-end/cyclic Conduit), `A011` (Sub-State Machine missing EntryState / cyclic parent), and `A012` (PoseVM cycle / disconnected `OutputPose`) in `Engine/Cooker`, surfacing inline warning/error badges on canvas nodes.
- [ ] **M59-D1.1 (`C59-15`)** — Audit all new/modified `.cpp` files (`<= 1,000` lines/TU), run `python scripts/check_architecture.py` and `python scripts/audit_editor_ui_colors.py`, and author a clean hierarchical sample controller showcase combining `State Alias` + `Conduit` + `Sub-State Machine` + visual `PoseGraph`.
- [ ] **M59-D1.2 (`C59-16`)** — Run Debug & Release builds (`-j 8`), pure-CPU CTest (`-L cpu -j 8`), Animation GPU tests (`-L gpu -j 1`), verify `500`-actor crowd runtime parity (`0%` regression vs. M55/M58 baseline), and publish `docs/reviews/M59_ANIMATOR_ARCHITECTURE_SCORECARD.md` and `docs/reviews/M59_CLOSURE_REPORT.md`.

---

## Verification Matrix

| Gate | Command / Evidence | Status |
| :--- | :--- | :---: |
| Build & CPU CTest (`Debug`) | `cmake --build build --config Debug ... -j 8` & `ctest -C Debug -L cpu -j 8` (`M59`/`M58`/`M55`/`M38`) | PENDING |
| Build & CPU CTest (`Release`) | `cmake --build build --config Release ... -j 8` & `ctest -C Release -L cpu -j 8` (`M59`/`M58`/`M55`/`M38`) | PENDING |
| Animation GPU CTest (`Release`) | `ctest -C Release -L gpu -j 1` (D3D12 + Vulkan 1.3 animation regression tests) | PENDING |
| Crowd Parity Benchmark (`500` actors) | Flattened M59 controller vs. flat M55/M58 baseline (`<= 1.02x` variance, `0` steady-state allocs) | PENDING |
| Architecture & Style Audit | `python scripts/check_architecture.py` (`0` violations) & `python scripts/audit_editor_ui_colors.py` (`0` unexplained literals) | PENDING |
| TU Size Audit | All new/modified `.cpp` files `<= 1,000` lines | PENDING |
| Interactive Desktop GUI Walkthrough | Live authoring of Alias, Conduit, Sub-State Machine & Pose Graph in `KiteEditor` | PENDING |
