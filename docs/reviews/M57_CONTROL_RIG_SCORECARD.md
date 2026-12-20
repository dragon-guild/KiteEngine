# Milestone 57 — Control Rig 2.0 Scorecard

- **Status:** Completed & Verified (`16/16` checkpoints across Waves 1–4, Phase `86.0`–`86.3`)
- **Closure Report:** [`M57_CLOSURE_REPORT.md`](M57_CLOSURE_REPORT.md)
- **Plan:** [`PLAN.md`](../milestones/MILESTONE_57_CONTROL_RIG_2_0/PLAN.md)
- **Architecture:** [`ARCHITECTURE.md`](../milestones/MILESTONE_57_CONTROL_RIG_2_0/ARCHITECTURE.md)
- **Verification Environment:** Windows CPU headless CTest (`16` scheduler threads / `15` dedicated `enkiTS` worker threads)

---

## 1. Performance & Architecture Metrics

| Metric | Command / Evidence | Target | Observed | Status |
| --- | --- | --- | --- | --- |
| Active ControlRig v2 Crowd Benchmark (`Release`, `500` actors × `30` frames) | `.\build\Tests\Release\KiteM57ControlRigBakingAndLinterTests.exe --actors 500 --frames 30` | `< 2.0 ms/frame` | **`0.574403 ms/frame`** (`0.23 s` watchdog wall) | PASS |
| Active ControlRig v2 Sanity Check (`Debug`, `60` actors × `10` frames) | `.\build\Tests\Debug\KiteM57ControlRigBakingAndLinterTests.exe` | Sanity pass | **`4.4818 ms/frame`** (`0.75 s` watchdog wall) | PASS |
| Steady-State `RigGraphVM::Execute` Heap Allocations | `KiteM57ControlRigRuntimeTests` (Debug & Release) | `0` allocs | `0` allocs | PASS |
| Architecture Boundary Check | `python scripts/check_architecture.py --root .` | `0` violations | `KITE_ARCH_CHECK PASS` (`1506` files, `37` CMake files) | PASS |
| M57 `Engine/Animation` & `Editor/UI` TU Modularity | Line count audit (excluding pre-existing `AssetLinter_Animation.cpp` at `1082` L) | `<= 1,000` lines/TU | Max **`881`** L (`RigGraphVM.cpp`) | PASS |

---

## 2. Regression Matrix (`8/8` Release & Debug CPU CTest)

Executed via `python scripts/run_with_watchdog.py --inactivity-timeout 120 -- ctest --test-dir build -C <Config> -L cpu -j 8 -R "^(KiteM55|KiteM57).*Tests$" --output-on-failure`:

| Suite | Release | Debug |
| --- | --- | --- |
| `KiteM55ComposablePoseVMTests` | PASS (`0.19 sec`) | PASS (`0.49 sec`) |
| `KiteM55SyncAndMotionWarpTests` | PASS (`0.13 sec`) | PASS (`0.16 sec`) |
| `KiteM55MontageAndNotifyStateTests` | PASS (`0.16 sec`) | PASS (`0.19 sec`) |
| `KiteM55LinkedLayersAndRigVMTests` | PASS (`0.06 sec`) | PASS (`0.19 sec`) |
| `KiteM55ClosureAndShowcaseTests` | PASS (`0.67 sec`) | PASS (`3.21 sec`) |
| `KiteM57ControlRigRuntimeTests` | PASS (`0.10 sec`) | PASS (`0.11 sec`) |
| `KiteM57ControlRigUITests` | PASS (`0.05 sec`) | PASS (`0.10 sec`) |
| `KiteM57ControlRigBakingAndLinterTests` | PASS (`0.23 sec`) | PASS (`0.91 sec`) |
| **Total real time** | **`0.69 sec` (`8/8`)** | **`3.23 sec` (`8/8`)** |

---

## 3. TU Line-Count Snapshot

| File | Lines | Notes |
| --- | ---: | --- |
| `Engine/Animation/src/RigGraphVM.cpp` | `881` | Split with `RigGraphVM_Controls.cpp` (`361`) and `RigGraphVMInternal.hpp` (`54`) |
| `Engine/Animation/src/RigGraphCompiler.cpp` | `872` | Dual-solve compilation & `Validate()` |
| `Engine/Animation/src/RigGraphAssetCodec.cpp` | `416` | Backward-compatible v1/v2 DSL codec |
| `Engine/Animation/src/RigGraphSequence.cpp` | `399` | Control keyframe tracks, BackwardSolver, ClipBaker |
| `Engine/Animation/src/RigGraphEditorDocument.cpp` | `138` | Bounded Undo/Redo & coalesced transactions |
| `Editor/UI/src/AnimationRigViewportGizmos.cpp` | `623` | 3D shapes, ray-pick, `ImGuizmo`, Pose Tools |
| `Editor/UI/src/AnimationRigGraphView.cpp` | `619` | 3-column layout, inspectors, pose/timeline/bake UI |
| `Editor/UI/src/AnimationRigGraphCanvas.cpp` | `409` | 2D `NodeCanvasWidget`, Forward/Backward tabs |
| `Editor/UI/src/AnimationRigHierarchyView.cpp` | `362` | Bones / Controls / Null Spaces tree |
| `Engine/Cooker/src/AssetLinter_Animation.cpp` | `1082` | Pre-existing `1023` L TU extended with `A009`–`A010` (`+71/-6` diff) |

---

## 4. Explicitly `NOT RUN` Items

- Interactive desktop `KiteEditor` GUI visual walkthrough (live mouse/keyboard authoring, `ImGuizmo` dragging, 2D node graph panning/wiring, and timeline scrubbing inside a live window): `NOT RUN` (headless verification environment).
- GPU-backed screenshot captures / non-primary GPU vendor validation for Control Rig 3D gizmos: `NOT RUN` (`M57` introduces zero custom GPU shaders/passes; gizmos use existing wireframe draw hooks).
