# Milestone 59 — Animator Architecture 3.5: State Alias, Conduit, Sub-State Machine & Visual PoseVM

- **Status:** Completed & Verified (`16/16` checkpoints — `Phase 88.0`–`88.3`, `4` Release Waves / `8` Batches `M59-A0`..`M59-D1` / `16` Atomic Checkpoints `M59-A0.1`..`M59-D1.2`, covering `16` Canonical Requirements `C59-01`..`C59-16`; interactive desktop GUI walkthrough `NOT RUN`; see [`M59_ANIMATOR_ARCHITECTURE_SCORECARD.md`](../../reviews/M59_ANIMATOR_ARCHITECTURE_SCORECARD.md) and [`M59_CLOSURE_REPORT.md`](../../reviews/M59_CLOSURE_REPORT.md)).
- **Baseline:** Post-M55 (`PoseVM`, `SyncGroupRuntime`, `AnimationMontage`, Linked Anim Layers, `RigGraphVM`) and Post-M58 (3-Mode Animation Studio, `ControlRigStudioPanel`, `RetargetToolPanel`, straight-edge FSM routing, Solo State Preview, Auto Layout, `MotionMatching` authoring).
- **Primary Outcome:** Upgrade KiteEngine's Animator Controller authoring and compilation architecture to handle AAA-scale character state machines (`20–50+` states) without `M × N` wire explosion or runtime performance loss:
  1. **`State Alias`** (UE5 Lyra-style multi-state outgoing groups) and **`Conduit`** (zero-frame condition routing hubs).
  2. **Hierarchical `Sub-State Machine`** with Entry/Exit proxy nodes and Breadcrumb navigation.
  3. **Visual `PoseVM / AnimGraph` Canvas** replacing the flat `PoseVM Nodes` list in `Layers` with a typed `Pose` dataflow node graph.
  4. **Live Breadcrumb Tracing & Linter Diagnostics (`A011`–`A014`)** (`A009`–`A010` are reserved for M57 Control Rig).
- **Scope Boundary:** Additive `.kiteasset` schema (`v1`/`v2` backward-compatible), zero-overhead compile-time flattening in `Engine/Animation/src/ControllerCompiler.cpp`, `AssetLinter` rules in `Engine/Cooker`, and Editor UI in `Editor/UI`. Zero new runtime `PoseVM` opcodes required for FSM hierarchy, zero heap allocations during steady-state `Query`/`Update`, and zero `RHI`, `Engine/Scene`, or `<imgui.h>` leakage into `Engine/Animation`.
- **Execution Plan:** [`PLAN.md`](PLAN.md).

---

## 1. Motivation & Zero-Overhead Compiler Flattening Strategy

While BlendSpace center-idle consolidation and `Any State` transitions simplify small locomotion graphs (e.g., `Lyra_Manny_Controller` reduced from `7` states / `19` transitions to `5` states / `8` transitions), real production characters (`20–50+` states spanning unarmed/armed locomotion, climbing, vaulting, combat stances, hit reactions, and cinematics) face three structural limitations:

1. **`M × N` Transition Explosion:** Connecting every grounded stance (`Standing`, `Crouching`, `Aiming`, `Sprint`, `Slide`) to shared airborne, damage, or interaction states quickly saturates the graph with redundant arrows whose conditions must be maintained in multiple places.
2. **Flat Single-Level State Graph:** All states share one global coordinate plane. Without nested **Sub-State Machines**, authors cannot encapsulate locomotion vs. airborne vs. combat sub-graphs into clean top-level blocks (`Locomotion ⇄ InAir ⇄ Combat`).
3. **Opaque `PoseVM` Layer Stack:** Although `AnimatorControllerDefinition` already stores `PoseGraphNodes` and `PoseGraphLinks`, the Editor currently exposes `PoseVM` nodes only as a flat palette/list inside the `Layers` tab without visual wiring, cycle checks, or live execution highlights.

**Architectural Principle — Flatten at Compile Time, Run Flat at Runtime:**
`State Alias`, `Conduit`, and `Sub-State Machine` are purely authoring and structuring abstractions. `ControllerCompiler` resolves and contracts every alias, conduit, and nested sub-machine into the exact flat `CompiledControllerProgram` state/transition table executed by `PoseVMExecutor` today — guaranteeing **0% steady-state runtime overhead** and **zero ABI churn** for `KiteRuntime` and crowd simulation.

---

## 2. Data Contracts & `.kiteasset` Schema Extensions (`Engine/Animation`)

All extensions live inside `Engine/Animation/include/Kite/AnimationDefinition.hpp` and remain strictly backward-compatible with existing `schemaVersion: 1` `.kiteasset` files (omitted blocks default to empty vectors / root scope):

### 2.1 `StateAliasDefinition` & `ConduitDefinition`

- **`StateAliasDefinition`:**
  - `AnimationId Id;`
  - `std::string Name;`
  - `std::vector<AnimationId> MemberStateIds;` (regular states or nested sub-machine entry/exit scopes represented by this alias)
  - `bool GlobalAllStates = false;` (optional shorthand matching UE5 "Global Alias" behavior)
  - `AnimationId ParentSubMachineId;` (empty = Root)
  - `glm::vec2 GraphPosition{ 0.0f };`
- **`ConduitDefinition`:**
  - `AnimationId Id;`
  - `std::string Name;`
  - `ConditionGroupDefinition EntryGate;` / optional gate `ConditionGroups` evaluated alongside incoming/outgoing edges
  - `AnimationId ParentSubMachineId;` (empty = Root)
  - `glm::vec2 GraphPosition{ 0.0f };`

### 2.2 `SubStateMachineDefinition`

- **`SubStateMachineDefinition`:**
  - `AnimationId Id;`
  - `std::string Name;`
  - `AnimationId ParentSubMachineId;` (empty = Root)
  - `AnimationId EntryStateId;` (target state/conduit/sub-machine entered when transitioning into this sub-machine)
  - `glm::vec2 GraphPosition{ 0.0f };`
- `StateDefinition` gains `AnimationId ParentSubMachineId;` (empty = Root).
- `TransitionDefinition` remains unchanged in shape; its `FromState` and `ToState` IDs may reference regular states, `StateAliasDefinition`, `ConduitDefinition`, `SubStateMachineDefinition`, or synthetic Entry/Exit proxy IDs inside the same scope.

### 2.3 Compiler Flattening Semantics (`ControllerCompiler.cpp`)

1. **Hierarchical Sub-State Machine Expansion:**
   - Validate parent hierarchy is acyclic and every non-empty `SubStateMachineDefinition` has a valid `EntryStateId`.
   - Resolve transitions targeting a sub-machine ID to that sub-machine's recursive `EntryStateId`.
   - Resolve transitions originating from a sub-machine ID (or its Exit proxy) by expanding to all regular leaf states belonging to that sub-machine (respecting transition priority).
   - Scope `Any State` transitions strictly to the containing sub-machine when defined inside one.
   - Emit `CompiledState::HierarchyPath` (e.g., `"Root / InAir / FallLoop"`) so the Editor can highlight active ancestor boxes and display the live breadcrumb path.
2. **`State Alias` Expansion:**
   - Expand outgoing transitions from an alias `A` to target `T` into one compiled transition per resolved member state `S ∈ A.MemberStateIds` (guarding against self-transitions unless `CanTransitionToSelf` is true and deduplicating identical `(From, To, Priority)` entries).
   - Record `SourceAliasId` and `SourceTransitionId` in optional debug metadata for live wire highlight propagation.
3. **`Conduit` Zero-Frame Path Contraction:**
   - Contract every path `From -> C1 -> C2 -> ... -> To` into direct compiled transitions `From -> To` whose `ConditionGroups` are the conjunctive Cartesian AND-product of all edge conditions and intermediate conduit gates along the path.
   - Reject Conduit-only cycles during compilation/validation with diagnostic code `A012`.
   - Combine `CrossfadeSeconds` / `BlendMode` deterministically from the terminal outgoing transition (with explicit documentation in Inspector tooltips).

---

## 3. Visual `PoseVM / AnimGraph` Canvas (`Editor/UI`)

The Animator workspace center pane gains a compact sub-mode switcher: **`State Machine | Pose Graph`**.

- **`State Machine` View:** Continues using `NodeCanvasWidget` with `StateMachineEdgeRouting = true`, `FocusDimUnrelatedWires = true`, and Breadcrumb navigation (`Root / Locomotion / ...`).
- **`Pose Graph` View:** Reuses `NodeCanvasWidget` in dataflow mode (`StateMachineEdgeRouting = false`) directly backed by the existing `AnimatorControllerDefinition::PoseGraphNodes` and `PoseGraphLinks` fields:
  - **Root Source Node:** `Root StateMachine` (emits base `Pose` pin from the flattened FSM).
  - **Authorable PoseVM Nodes (14+ types):** `EvaluateSlot`, `InvokeLinkedLayer`, `ExecuteRigGraph`, `SaveCachedPose`, `UseCachedPose`, `BlendByBool`, `BlendByInt`, `SelectPoseByEnum`, `ApplyLocomotionWarping`, `ApplyFootIK`, `ApplyLookAtIK`, `ApplyHandIK`, `ApplyChainIK`, `ApplySpringBones`.
  - **Sink Node:** `OutputPose` (consumes final evaluated `Pose`).
  - **Compile & Fallback Rule:** When `PoseGraphLinks` is non-empty, `ControllerCompiler` executes a deterministic topological sort of the DAG (rejecting cycles via `A014`). When `PoseGraphLinks` is empty, legacy sequential `PoseGraphNodes` ordering remains intact for 100% backward compatibility.

---

## 4. Authoring-to-Runtime Data Flow

```mermaid
flowchart LR
    subgraph Authoring ["Editor/UI (Animation Studio)"]
        FSM["State Machine Canvas (Aliases, Conduits, Sub-FSMs)"]
        PG["Pose Graph Canvas (Typed Pose Pins)"]
    end

    subgraph Asset ["Engine/Animation (.kiteasset)"]
        DEF["AnimatorControllerDefinition (Backward-Compatible DSL)"]
    end

    subgraph Compile ["ControllerCompiler (Offline / Editor Preview)"]
        FLAT["Flatten Sub-FSMs -> Expand Aliases -> Contract Conduits"]
        DAG["Validate & Topological-Sort PoseGraph DAG"]
        PROG["CompiledControllerProgram (Flat States + PoseVM Bytecode)"]
    end

    subgraph Runtime ["Zero-Overhead Execution"]
        EXEC["PoseVMExecutor (Zero-Alloc, Same Crowd Perf)"]
        TRACE["Debug HierarchyPath & Active/Pruned Op Stats"]
    end

    FSM --> DEF
    PG --> DEF
    DEF --> FLAT
    DEF --> DAG
    FLAT --> PROG
    DAG --> PROG
    PROG --> EXEC
    EXEC --> TRACE
    TRACE -.-> FSM
    TRACE -.-> PG
```

---

## 5. Diagnostics, Linter Rules (`A011`–`A014`) & Architecture Invariants

> **Note:** Diagnostic codes `A009` and `A010` are already assigned to M57 Control Rig in `Engine/Cooker/src/AssetLinter_Animation.cpp` (`A009`: Control parent/limits Error; `A010`: ForwardSolve vs BackwardSolve coverage Warning). M59 Animator Architecture rules are numbered `A011`–`A014`.

| Code | Severity | Rule |
| :---: | :---: | :--- |
| `A011` | Warning/Error | `StateAlias` has zero valid member states (Warning) or references a missing/deleted state ID (Error). |
| `A012` | Warning/Error | `Conduit` has no outgoing transition (dead-end Warning) or forms a Conduit-only cycle (Error). |
| `A013` | Error | `SubStateMachine` has a missing/invalid `EntryStateId`, missing parent, or cyclic parent chain. |
| `A014` | Warning/Error | `PoseGraph` contains unknown link endpoints or a dependency cycle (Error), or a disconnected `OutputPose` (Warning). |

### Architecture Invariants
- Zero `RHI`, `Engine/Scene`, Jolt, or `<imgui.h>` includes inside `Engine/Animation`.
- Zero steady-state heap allocations during `PoseVMExecutor::Evaluate()` and `BlendSpace` / `StateMachine` updates.
- Every new or modified `.cpp` file stays `<= 1,000` lines.
- `python scripts/check_architecture.py` and `python scripts/audit_editor_ui_colors.py` report `0` violations across all checkpoints.
