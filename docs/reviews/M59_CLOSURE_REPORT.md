# Milestone 59 — Animator Architecture 3.5 Closure Report

- **Status:** Completed & Verified (`16/16` checkpoints across Waves 1–4; interactive desktop GUI walkthrough `NOT RUN`).
- **Scorecard:** [`M59_ANIMATOR_ARCHITECTURE_SCORECARD.md`](M59_ANIMATOR_ARCHITECTURE_SCORECARD.md).
- **Plan / Architecture:** [`PLAN.md`](../milestones/MILESTONE_59_ANIMATOR_ARCHITECTURE_3_5/PLAN.md) · [`ARCHITECTURE.md`](../milestones/MILESTONE_59_ANIMATOR_ARCHITECTURE_3_5/ARCHITECTURE.md).

## 1. Delivered Capabilities

1. **Wave 1 — `State Alias` & `Conduit` (`f99905b2`, `6388af20`):**
   - Added backward-compatible `StateAliasDefinition` and `ConduitDefinition` across `AnimationDefinition.hpp`, `AnimationAssetCodec.cpp`, and undoable `AnimatorEditorDocument` CRUD/selection.
   - Implemented deterministic compile-time flattening in `Engine/Animation/src/ControllerHierarchyFlattener.{hpp,cpp}`: member-state fan-out, self-transition guards, OR-of-AND Cartesian `ConditionGroups` contraction, Conduit cycle rejection, and debug provenance (`SourceTransitionId`, `SourceAliasId`, `SourceConduitIds`).
   - Built distinct `[Alias]` and `[Conduit]` FSM canvas nodes, catalog creation entries, tagged deterministic node IDs (`0x10000000`–`0x50000000`), and shared `ConditionGroups` / `Transitions` Inspector cards.

2. **Wave 2 — Hierarchical `Sub-State Machine` & Breadcrumb Navigation (`f99905b2`, `2cd7d379`):**
   - Added `SubStateMachineDefinition` (`ParentSubMachineId`, `EntryStateId`, `GraphPosition`), scoped `Any State`, recursive Entry resolution, descendant Exit fan-out, parent-cycle rejection, and `CompiledState::HierarchyPath` emission.
   - Added Breadcrumb navigation strip (`Root > Locomotion > ...`), `Up` button, double-click drill-down, `Group` toolbar action (`GroupStatesIntoSubStateMachine` with single-transaction cross-boundary re-wiring and Undo/Redo), `Parent Scope` combo (`MoveStateToSubMachine`), and scope-filtered canvas/auto-layout.

3. **Wave 3 — Visual `PoseVM / AnimGraph` Canvas (`ce3695d7`):**
   - Added dedicated `Editor/UI/src/AnimationPoseGraphView.cpp` (`673` lines, `0` raw color literals) with `FSM | Pose` sub-mode toggle inside Animator's center pane.
   - Built `BuildPoseGraphCanvasModel()` over `PoseGraphNodes`/`PoseGraphLinks` with typed `"Pose"` pins, virtual `Root StateMachine` / `Output Pose` endpoints, implicit sequential preview wires when unlinked, DFS DAG cycle guards, and a 21-entry catalog.
   - Added `PoseOpSourceNodeIds` and `PoseNodeToOpIndex` on `CompiledControllerProgram` for live per-node `Active` / `Pass` / `LOD` badges.

4. **Wave 4 — Live Breadcrumb Tracing, `AssetLinter` `A011`–`A014`, Showcase & Bug Fixes (`147ff2e1`, `87828109`):**
   - Wired live `ActiveHierarchyPath` readout with a `"Jump"` button in `Live Runtime`, plus active `StateAlias`, `Conduit`, parent `Sub-FSM`, and wire highlights during transitions.
   - Extended `flagErrorStatesFromDiag` to match `StateAliases`, `Conduits`, `SubStateMachines`, and `PoseGraphNodes`.
   - Added `AssetLinter` rules `A011`–`A014` in `Engine/Cooker/src/AssetLinter_Animation.cpp` (preserving M57 Control Rig's `A009`/`A010`), including raw DSL fallback parsing so malformed/cyclic controllers are diagnosed rather than silently skipped.
   - Authored `Samples/LyraAniGym/Content/characters/Lyra_Manny/Lyra_Manny_Hierarchical_Showcase.kiteasset` (without altering `Lyra_Manny_Controller.kiteasset`), verified with `0` `A011`–`A014` diagnostics.

## 2. Key Bugs Found & Fixed During Verification

- **`AnimationAssetCodec::CompileStateMachineFromDefinition` crash (`0xc0000409`):** Previously called `names.at(transition.FromState/ToState)` on raw authored transitions, throwing `std::out_of_range` whenever a controller contained a `StateAlias`, `Conduit`, or `SubStateMachine`. Fixed in `87828109` by resolving `EntryStateId` via `program->EntryStateIndex` and mirroring flattened `program->Transitions`.
- **`AnimatorEditorDocument::SetEntryState` rejection:** Previously accepted only regular `State` IDs, blocking root `SubStateMachine` entry assignment. Fixed in `147ff2e1` to accept `State`, `SubStateMachine`, or `Conduit` IDs.
- **`AssetLinter` silent skip on malformed controllers:** `LoadAnimatorController` rejected cyclic/dangling controllers before `A011`–`A014` could run. Fixed in `147ff2e1` with a targeted raw `AssetDSL` parse fallback.
- **Brittle M58 catalog count check:** Updated `Test_M58AnimationStudioSuite.cpp` (`6388af20`) to verify 4 `"States"` entries rather than total catalog size.

## 3. Commit History (Local on `main`, Not Pushed)

- `73aacd72` — `docs(m59): add Milestone 59 Animator Architecture 3.5 specification and execution plan`
- `f99905b2` — `feat(m59): add StateAlias, Conduit, and SubStateMachine schema, codec, and compiler flattening`
- `6388af20` — `feat(m59): add StateAlias and Conduit authoring UI on Animator FSM and Wave 1 test suite`
- `2cd7d379` — `feat(m59): add hierarchical Sub-State Machine canvas, Breadcrumb navigation, grouping, and Wave 2 tests`
- `ce3695d7` — `feat(m59): add visual PoseVM AnimGraph canvas, DAG authoring, and Wave 3 tests`
- `147ff2e1` — `feat(m59): add live Breadcrumb tracing, AssetLinter A011-A014 rules, and Wave 4 verification tests`
- `87828109` — `feat(m59): mirror flattened transitions in AnimationControllerCompiler and add Lyra hierarchical showcase`

## 4. Residual Notes & `NOT RUN` Items

- **Interactive Desktop GUI Walkthrough:** `NOT RUN` — all verification was performed via headless builds, CTest CPU/GPU suites, and CLI benchmarks.
- **Pre-existing Large TUs:** New M59 `.cpp` files are well under `1,000` lines (`ControllerHierarchyFlattener.cpp`: `400`, `AnimationPoseGraphView.cpp`: `673`). Pre-existing modified TUs (`ControllerCompiler.cpp`: `1732`, `AssetLinter_Animation.cpp`: `1330`, `AnimationControllerModel.cpp`: `1667`, `AnimationControllerGraphView.cpp`: `2576`) remain above `1,000` lines and are candidates for future mechanical splitting.
