# Milestone 57 — Control Rig 2.0: Controls Hierarchy, Interactive 2D/3D Authoring, Backward Solve & Clip Baking

- **Status:** In Progress (`Phase 86.0`–`86.3` — `4` Release Waves / `8` Batches `M57-A0`..`M57-D1` / `16` Atomic Checkpoints `M57-A0.1`..`M57-D1.2`, covering `16` Canonical Requirements `C57-01`..`C57-16`).
- **Baseline:** Post-M55 (`RigGraph` v1 / `RigGraphVM` 20 opcodes, `KTDC RIGG`, `ExecuteRigGraph` in `PoseVM`, `AnimationRigGraphView` basic list UI, `AssetLinter` `A007`–`A008`), M56 (`EditorTheme` Matte Graphite & Warm Amber tokens, `EditorWidgets_Chrome`), M40 (`Editor/UI/` `KiteEditorUI`, `NodeCanvasWidget`, `ImGuizmo`).
- **Scheduling & Handoffs:** Purely additive, backward-compatible evolution of M55's `RigGraph` subsystem. Schema v1 `.kiteasset` and `KTDC RIGG` v1 payloads continue to load and execute identically with zero re-authoring. Zero RHI, `Engine/Scene`, `Jolt/`, or `imgui.h` coupling inside `Engine/Animation`.
- **Execution Plan:** [`PLAN.md`](PLAN.md).

---

## 1. Architectural Evolution & Production Gaps Addressed

Milestone 55 established KiteEngine's pure-CPU `RigGraphVM` (`AssetKind::AnimationRigGraph`, `KTDC RIGG`) for forward procedural bone constraints. Milestone 57 elevates it into a full **Control Rig 2.0** authoring and runtime system across four focused pillars:

1. **Controls Hierarchy, Null Spaces, Limits & Dual Solve (`C57-01`–`C57-04`):**
   - Introduce `RigControlDefinition` (with `ValueType`, `ParentSpace`, `OffsetTransform`, `DefaultTransform`, `Limits`, `Shape`, `ShapeScale`, `ShapeColor`, `Visible`), `RigNullDefinition` (space anchors for World/Root/Pelvis/Hand space switching), and `RigPosePresetDefinition`.
   - Split authoring graphs into `ForwardNodes` (alias over legacy `Nodes`: Control → Bone) and `BackwardNodes` (Bone → Control).
   - Add 6 opcodes (`GetControl`, `SetControl`, `SpaceSwitch`, `TransformMul`, `TransformInverse`, `FullBodyIK`), preserving numeric codes `0..19` verbatim.
   - Expose zero-alloc `RigControlStateBuffer` through `PoseEvalContext`, `AnimatorComponent`, `SceneAnimationSystem`, and `ScriptableEntity` runtime APIs.
   - Upgrade `KTDC RIGG` cooking to `ProducerSchemaVersion = 2u` while retaining full v1 read compatibility.

2. **2D Node Graph Canvas, Rig Hierarchy & Full Inspectors (`C57-05`–`C57-08`):**
   - Introduce pure-CPU `RigGraphEditorDocument` with bounded Undo/Redo and coalesced drag transactions.
   - Decompose `AnimationStudioMode::RigGraph` UI across modular TUs (`AnimationRigHierarchyView.cpp`, `AnimationRigGraphCanvas.cpp`, `AnimationRigGraphView.cpp`, keeping every TU `<= 1,000` lines).
   - Upgrade authoring to the shared `NodeCanvasWidget` with typed colored pins (`Transform`, `Vec3`, `Quat`, `Float`, `Bone`, `Control`), Forward/Backward Solve tabs, wire-drop creation popup, and compile diagnostic badges.
   - Expose every `RigGraphOpCode` field and `RigControlDefinition` property (including live test value sliders driving `m_PreviewRigControlState`).

3. **Interactive 3D Viewport Control Gizmos & Pose Tools (`C57-09`–`C57-12`):**
   - Render 3D wireframe control shapes (`Circle`, `Box`, `Sphere`, `Diamond`, `Arrow`) via `RigGraphVM::ComputeControlWorldTransforms()`.
   - Add CPU ray-picking (`ScreenRay` + screen-radius fallback) for hover/click control selection with zero extra GPU passes.
   - Integrate `ImGuizmo` (`W`/`E`/`R` Translate/Rotate/Scale, `X` Local/World) directly over the preview viewport with limit clamping and coalesced Control Pose Undo/Redo.
   - Add Pose Tools: `Reset Selected`/`Reset All`, `Mirror Pose (L <-> R)`, `Copy`/`Paste Pose`, and named `PosePresets` persisted inside `.kiteasset` v2.

4. **Control Keyframing, Backward Solve, Clip Baking & Linter (`C57-13`–`C57-16`):**
   - Add pure-CPU `RigGraphSequence` (keyframed `RigControlTrack` channels + `Linear`/`Stepped`/`CubicSpline` evaluation) with Auto-Key timeline workflow.
   - Add `RigGraphBackwardSolver::SolveFromClip()` converting any `AnimationClip` into editable Control keyframes via `BackwardOps` (with direct bone-to-control fallback when `BackwardOps` is empty).
   - Add `RigGraphClipBaker::BakeToClip()` sampling `ForwardSolve` into `AnimationClipDefinition` bone channels + float curves with tolerance-based linear key reduction (ready for `KTDC ANIM` quantized cooking).
   - Add `AssetLinter` rules **`A009`** (Error: control parent cycle / missing parent / invalid limits) and **`A010`** (Warning: Forward/Backward control coverage mismatch), plus full round-trip and `500`-actor crowd regression verification.

---

## 2. Layered Module Ownership (`scripts/architecture_rules.json`)

| Layer | Module(s) | Owns in M57 | Must Exclude |
|---|---|---|---|
| **Level 2** | `Engine/Animation` (`OBJECT`) | `RigGraph` v2 schema (`Controls`, `Nulls`, `Limits`, `PosePresets`, `BackwardNodes`), opcodes `20..25`, `RigControlStateBuffer`, `RigGraphVM::ExecuteBackward`, `ComputeControlWorldTransforms`, `RigGraphEditorDocument`, `RigGraphSequence`, `RigGraphBackwardSolver`, `RigGraphClipBaker`. | `RHI`, `Scene`, `SceneRendering`, `Jolt/`, `<imgui.h>` |
| **Level 3** | `Engine/Scene` (`OBJECT`) | `AnimatorComponent` `RigControlOverrides` / pending runtime override maps, `SceneAnimationSystem` binding into `PoseEvalContext`, `ScriptableEntity` Control Rig API (`SetRigControlTransform`, `SetRigControlFloat`, `ResetRigControl`, `ResetAllRigControls`). | `SceneRendering`, GPU/RHI headers, `<imgui.h>` |
| **Level 5** | `Engine/Cooker` | `RigGraphCooker` `ProducerSchemaVersion = 2u` (`KiteRigGraphCookV2`), `AssetLinter_Animation` rules `A009`–`A010`. | `Editor/UI` |
| **Level 5** | `Editor/UI` (`KiteEditorUI`) | `AnimationRigHierarchyView.cpp`, `AnimationRigGraphCanvas.cpp`, `AnimationRigViewportGizmos.cpp`, upgraded `AnimationRigGraphView.cpp` (full inspector, pose tools, timeline/bake controls), `AnimationStudioPreview.cpp` hooks. | Direct bypass of `RigGraphEditorDocument` |
| **Level 5** | `Tests` | `KiteM57ControlRigRuntimeTests`, `KiteM57ControlRigUITests`, `KiteM57ControlRigBakingAndLinterTests`. | — |

---

## 3. Data-Flow Pipeline

```mermaid
flowchart LR
    subgraph Author ["Authoring (Editor/UI - KiteEditorUI)"]
        Hier["Rig Hierarchy (Bones / Controls / Nulls)"]
        Canvas["2D NodeCanvasWidget (Forward / Backward)"]
        Gizmo["3D Shapes + CPU Pick + ImGuizmo + Pose Tools"]
        SeqUI["Control Timeline & Auto-Key"]
    end

    subgraph Core ["Pure CPU Core (Level 2 - Engine/Animation)"]
        Doc["RigGraphEditorDocument (Undo/Redo)"]
        Prog["RigGraphProgram v2 (ForwardOps + BackwardOps)"]
        CtrlBuf["RigControlStateBuffer (Zero-Alloc)"]
        Seq["RigGraphSequence"]
        Back["RigGraphBackwardSolver"]
        Bake["RigGraphClipBaker (+ Key Reduction)"]
    end

    subgraph Runtime ["Cooked & Runtime"]
        Cook["KTDC RIGG v2 + AssetLinter A009-A010"]
        Scene["ScriptableEntity -> PoseEvalContext -> PoseVM"]
        Clip["AnimationClip -> KTDC ANIM"]
    end

    Hier --> Doc
    Canvas --> Doc
    Doc --> Prog
    Gizmo --> CtrlBuf
    SeqUI --> Seq
    Seq --> CtrlBuf
    CtrlBuf --> Prog
    Clip --> Back --> Seq
    Prog --> Bake --> Clip
    Doc --> Cook --> Scene
```

---

## 4. Schema v2 & Binary Contracts

- **`kRigGraphSchemaVersionV1 = 1u`**, **`kRigGraphSchemaVersion = 2u`**.
- `RigGraphDefinition::Validate()` and `AnimationAssetCodec::DecodeRigGraph()` accept both `1u` and `2u`.
- `RigGraphProgram::SerializeToKTDC()` writes v2 payload (`RIGG` FourCC with schema version `2u`, controls, nulls, `Ops`, `BackwardOps`); `DeserializeFromKTDC()` accepts both `1u` and `2u` seamlessly.
- All new opcodes (`20..25`) are strictly appended after existing M55 opcodes (`0..19`).
- All non-inline exported class methods in `Engine/Animation` and `Engine/Scene` carry `KITE_API` for `KiteEngine.dll` shared builds.

---

## 5. Performance Budgets & Explicit Non-Goals

- **Zero-Alloc Hot Path:** `RigGraphVM::Execute()` and `ExecuteBackward()` perform `0` heap allocations in steady state once `RigGraphScratch` and `RigControlStateBuffer` are initialized.
- **500-Actor Crowd Budget:** Release `500` actors × `30` frames with active `RigGraph` v2 (`GetControl` + `TwoBoneIK` + `TwistDistribute` + `CorrectivePoseDriver`) stays `< 2.0 ms/frame` with no regression vs M55.
- **Explicit Non-Goals:** Modular Rig template composition, Construction Script graph execution, live Sequencer multi-track integration, facial RigLogic / LiveLink, and GPU compute control solving remain outside Milestone 57 scope.
