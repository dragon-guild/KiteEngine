# Milestone 55 — Animation Architecture 3.0 Plan

- **Status:** **Proposed (`0/20` checkpoints)** — Phase `84` additive architectural upgrade atop M19 (`PoseVM` & `ActionLayerRuntime`), M22 (URO & Bone LOD), [M29](../MILESTONE_29_VIRTUAL_SHADOW_MAPS/PLAN.md), [M29C](../MILESTONE_29C_ANIMATION_PERFORMANCE_AND_COMPRESSION/PLAN.md), [M38 Character Animation & Deformation 2.0](../MILESTONE_38_ANIMATION_SYSTEM_2_0/PLAN.md), [M40](../MILESTONE_40_EDITOR_UI_ARCHITECTURE_AND_REDESIGN/PLAN.md), [M43](../MILESTONE_43_TERRAIN_2_0_AND_INFINITE_WORLD/PLAN.md), [M44](../MILESTONE_44_NANITE_2_0_STREAMING_FOLIAGE_TESSELLATION/PLAN.md), [M47](../MILESTONE_47_HARDWARE_RAY_TRACING/PLAN.md), and [M54](../MILESTONE_54_RENDER_AND_MATERIAL_PERFORMANCE_HARDENING/PLAN.md).
- **Execution Structure:** **5 Release Waves / 10 Batches (`M55-A0`..`M55-E1`) / 20 Atomic Checkpoints (`M55-A0.1` → `M55-E1.2`)** across Phases `84.0`–`84.4`, covering all **15 canonical requirements (`C55-01`..`C55-15`)**.
- **Architecture Specification:** [`ARCHITECTURE.md`](ARCHITECTURE.md).
- **Watchdog Governance:** Wrap every multi-second build, CTest, soak, and script command with `python scripts/run_with_watchdog.py --inactivity-timeout 120 -- ...`, use `-j 8` for builds & `-L cpu` tests, and keep `-L gpu` tests sequential (`-j 1`) per [`GEMINI.md`](../../../GEMINI.md).

---

## 1. Executive Summary, Release Waves & Non-Goals

1. **Wave 0 (`M55-A0`–`A1`, Phase `84.0`) — Unified Composable `PoseVM` & Inline Procedural Stack:** Introduce pure-CPU `PoseEvalContext` (callbacks + LWC snapshots + per-actor state pointers), extend `CompiledPoseOpKind` with conditional/cached pose ops (`BlendByBool`, `BlendByInt`, `SelectPoseByEnum`, `SaveCachedPose`, `UseCachedPose`) and inline procedural ops (`ApplyLocomotionWarping`, `ApplyFootIK`, `ApplyLookAtIK`, `ApplyHandIK`, `ApplyChainIK`, `ApplySpringBones`), update `ControllerCompiler` register liveness & LOD pruning, and preserve automatic fallback to M38 ECS post-eval loops whenever `HasInlineProceduralOps() == false`.
2. **Wave 1 (`M55-B0`–`B1`, Phase `84.1`) — Sync Groups, Live `SyncMarker` Alignment & Root Motion Warping:** Activate `SyncMarkerDefinition` at runtime via `SyncGroupRuntime` (`Leader` / `Follower` / `AutoHighestWeight`) across `BlendSpace1D`, `BlendSpace2D`, and transitions so feet stay phase-locked across walk/run/strafe blends. Add `MotionWarpSolver` (`Engine/Animation`) + `MotionWarpTargetComponent` (`Engine/Scene`, M25 reflected codec, LWC `glm::dvec3` targets, and optional 2-actor paired sync anchors) for accurate root-motion attacks, vaults, and ledges.
3. **Wave 2 (`M55-C0`–`C1`, Phase `84.2`) — Action Montage System, Slot Composition & Duration Notify State Windows:** Add `AssetKind::AnimationMontage` (`KTDC MNTG`, `AnimationMontageDefinition`, `CompiledMontage`) supporting named branching sections (`JumpToSection`, `SetNextSection`, inertialized jumps), Pose Graph slot injection (`EvaluateSlot`), root-motion dominance, and `AnimationNotifyStateDefinition` intervals guaranteeing `1 Begin : N Tick : 1 End` delivery into `ScriptableEntity` (`OnAnimationNotifyBegin`/`Tick`/`End`) even across interruptions or section jumps.
4. **Wave 3 (`M55-D0`–`D1`, Phase `84.3`) — Linked Anim Layers / Sub-Graphs & Pure-CPU Control Rig VM (`KTDC RIGG`):** Implement `AnimLayerInterfaceDefinition`, `CompiledPoseOpKind::InvokeLinkedLayer`, and zero-alloc `AnimatorInstanceState::LinkLayerProgram(...)` runtime sub-graph hot-swapping for weapons/stances/mounts. Implement `AssetKind::AnimationRigGraph` (`KTDC RIGG`) + `RigGraphProgram` + pure-CPU `RigGraphVM` (~20 opcodes incl. `TwistDistribute`, `CorrectivePoseDriver`, `AimConstraint`, `ParentConstraint`, `TwoBoneIK`, `FABRIK`, `FBIKPelvisConstraint`, `SpringStep`, math ops) callable inside `PoseVM` via `ExecuteRigGraph`.
5. **Wave 4 (`M55-E0`–`E1`, Phase `84.4`) — Animation Studio 3.0 Tooling, `AssetLinter` `A005`–`A008` & Real-Asset Showcase:** Expand `Editor/UI/` `AnimationStudioPanel` (`AnimationMontageView`, `AnimationRigGraphView`, timeline NotifyState/SyncMarker/MotionWarp tracks, composable PoseVM node graph, all `<= 1,000`L/TU), wire `CookGraphBuilder` / `ProjectCooker` / `AssetLinter` `A005`–`A008` / `verify_runtime_export.py`, validate a real multi-clip humanoid character on [`Island_Map.kitescene`](../../../Samples/Sandbox/Content/scenes/Island_Map.kitescene), and publish `docs/reviews/M55_ANIMATION_SCORECARD.md` & `M55_CLOSURE_REPORT.md`.

**Explicit Non-Goals:** `XPBD` cloth / hair strand simulation, Multi-Track Cinematic Sequencer, GPU ML muscle deformers, and LiveLink / MetaHuman RigLogic middleware remain out of scope; `Engine/Animation` keeps zero RHI, `Engine/Scene`, and `Jolt/` dependencies (`scripts/architecture_rules.json` `0` allowances).

---

## 2. Atomic Checkpoint Schedule (`M55-A0.1`..`M55-E1.2`)

### Wave 0 — Unified Composable `PoseVM` & Inline Procedural Stack (`M55-A0.1`..`M55-A1.2`)

| Checkpoint | Req IDs | Primary Files / Targets | Concrete Deliverable & Batch Gate |
|---|---|---|---|
| **M55-A0.1** | `C55-01` | `Engine/Animation/include/Kite/` (new `PoseEvalContext.hpp`, [`CompiledControllerProgram.hpp`](../../../Engine/Animation/include/Kite/CompiledControllerProgram.hpp)), [`Engine/Scene/src/SceneAnimationSystem.cpp`](../../../Engine/Scene/src/SceneAnimationSystem.cpp) | Define pure-CPU `PoseEvalContext` (world callbacks `ContactTraceFn`/`WindSampleFn`/`CurveSampleFn`, LWC `glm::dvec3` snapshot, non-owning procedural config/state pointers) and wire `AnimatorInstanceState::ExecuteActiveOps(..., const PoseEvalContext*)` without breaking M38 call signatures. |
| **M55-A0.2** | `C55-02` | `Engine/Animation/` (`CompiledControllerProgram.hpp`, `ControllerCompiler.cpp`, `PoseVMExecutor.cpp`, new `PoseVMExecutor_M55Ops.cpp`) | Implement conditional & cached opcodes (`BlendByBool`, `BlendByInt`, `SelectPoseByEnum`, `SaveCachedPose`, `UseCachedPose`) plus `ControllerCompiler` DAG register liveness & downward `MaxLOD` pruning (`<= 1,000`L/TU). |
| **M55-A1.1** | `C55-01`, `C55-03` | `Engine/Animation/` (`AnimationDefinition.hpp`, `PoseVMExecutor_M55Ops.cpp`), [`Engine/Scene/src/SceneAnimationProceduralIK.cpp`](../../../Engine/Scene/src/SceneAnimationProceduralIK.cpp), [`Engine/Scene/src/SceneAnimationLocomotion.cpp`](../../../Engine/Scene/src/SceneAnimationLocomotion.cpp) | Implement inline procedural opcodes (`ApplyLocomotionWarping`, `ApplyFootIK`, `ApplyLookAtIK`, `ApplyHandIK`, `ApplyChainIK`, `ApplySpringBones`); add `HasInlineProceduralOps()` guard in `SceneAnimationSystem` preserving zero-regression M38 ECS fallback (`0` scene/RHI coupling in `Engine/Animation`). |
| **M55-A1.2** | `C55-01`..`C55-03` | `Tests/` (new `Test_M55ComposablePoseVM.cpp`, `Tests/CMakeLists.txt`) | Add `KiteM55ComposablePoseVMTests` verifying cached pose reuse, bool/int/enum branch pruning, post-IK additive recoil layering inside `PoseVM`, worker scratch isolation on `enkiTS`, and 100% M38 legacy controller parity. |

### Wave 1 — Sync Groups, Live `SyncMarker` Alignment & Root Motion Warping (`M55-B0.1`..`M55-B1.2`)

| Checkpoint | Req IDs | Primary Files / Targets | Concrete Deliverable & Batch Gate |
|---|---|---|---|
| **M55-B0.1** | `C55-04` | `Engine/Animation/` (new `SyncGroupRuntime.hpp/.cpp`, [`BlendSpace1D.hpp`](../../../Engine/Animation/include/Kite/BlendSpace1D.hpp), [`BlendSpace2D.hpp`](../../../Engine/Animation/include/Kite/BlendSpace2D.hpp), `PoseVMExecutor.cpp`) | Wire `SyncMarkerDefinition` intervals (`Marker[i] -> Marker[i+1]`) into `SyncGroupRuntime` (`Leader` / `Follower` / `AutoHighestWeight`) across `BlendSpace1D`, `BlendSpace2D`, and transitions with graceful fallback to normalized phase when markers are absent. |
| **M55-B0.2** | `C55-05` | `Engine/Animation/` (new `MotionWarping.hpp/.cpp`, [`AnimationClip.hpp`](../../../Engine/Animation/include/Kite/AnimationClip.hpp), [`AnimationAssetCodec.cpp`](../../../Engine/Animation/src/AnimationAssetCodec.cpp)) | Author `MotionWarpWindowDefinition` intervals (`WindowId`, `StartTime`, `EndTime`, `WarpTargetName`, `WarpTranslation`, `WarpRotation`) in clips/codecs and implement `MotionWarpSolver` steering remaining root-motion integral smoothly toward local-space targets with reach clamping. |
| **M55-B1.1** | `C55-06` | `Engine/Scene/` ([`AnimationComponents.hpp`](../../../Engine/Scene/include/Kite/AnimationComponents.hpp), [`SceneAnimationComponentCodecs.cpp`](../../../Engine/Scene/src/SceneAnimationComponentCodecs.cpp), [`SceneAnimationLocomotion.cpp`](../../../Engine/Scene/src/SceneAnimationLocomotion.cpp)) | Add `MotionWarpTargetComponent` (M25 reflected codec, LWC `glm::dvec3` world targets, optional `PairedTargetEntity` + `PairedTargetBone` anchor lookup) and feed active targets via `PoseEvalContext` into `MotionWarpSolver` & root-motion character capsule integration. |
| **M55-B1.2** | `C55-04`..`C55-06` | `Tests/` (new `Test_M55SyncAndMotionWarp.cpp`, `Tests/CMakeLists.txt`) | Add `KiteM55SyncAndMotionWarpTests` verifying left/right footstep phase alignment across mismatched clip durations in `BlendSpace1D`/`2D`, `±100 km` LWC root-motion target landing precision, reach-limit clamping, and paired 2-actor sync convergence. |

### Wave 2 — Action Montage System, Slot Composition & Duration Notify State Windows (`M55-C0.1`..`M55-C1.2`)

| Checkpoint | Req IDs | Primary Files / Targets | Concrete Deliverable & Batch Gate |
|---|---|---|---|
| **M55-C0.1** | `C55-07` | [`Engine/Asset/include/Kite/AssetDSL.hpp`](../../../Engine/Asset/include/Kite/AssetDSL.hpp), `Engine/Animation/` (new `AnimationMontage.hpp/.cpp`, `AnimationAssetCodec.cpp`), `Engine/Cooker/` (new `MontageCooker.hpp/.cpp`) | Register `AssetKind::AnimationMontage` across Asset/Cooker (`KTDC MNTG`), implement `AnimationMontageDefinition` (`MontageSection`, `SlotName`, `RootMotionDominance`, `AnimationNotifyStateDefinition`, `MotionWarpWindows`) & `CompiledMontage` builder/codec. |
| **M55-C0.2** | `C55-07`, `C55-08` | `Engine/Animation/` ([`ActionLayerRuntime.cpp`](../../../Engine/Animation/src/ActionLayerRuntime.cpp), `PoseVMExecutor_M55Ops.cpp`, `Animator.hpp/.cpp`) | Upgrade `ActionLayerRuntime` for `CompiledMontage` playback (`MontagePlay`, `MontageStop`, `MontageJumpToSection`, `MontageSetNextSection`, inertialized section transitions) and implement `CompiledPoseOpKind::EvaluateSlot` (`O(1)` register pass-through when idle). |
| **M55-C1.1** | `C55-09` | `Engine/Animation/` (`CompiledControllerProgram.hpp`, `ActionLayerRuntime.cpp`), `Engine/Scene/` (`AnimationComponents.hpp`, [`ScriptableEntity.hpp`](../../../Engine/Scene/include/Kite/ScriptableEntity.hpp), `SceneAnimationPresentation.cpp`) | Track `uint64_t ActiveNotifyMask` per `MontagePlaybackInstance` and dispatch guaranteed paired `Begin` / `Tick(progress)` / `End(interrupted)` notifications to `AnimationEventBufferComponent` & `ScriptableEntity` ABI callbacks (including preemption & section jumps). |
| **M55-C1.2** | `C55-07`..`C55-C09` | `Tests/` (new `Test_M55MontageAndNotifyState.cpp`, `Tests/CMakeLists.txt`) | Add `KiteM55MontageAndNotifyStateTests` verifying section chaining (`Attack1 -> ComboFollowup -> Recover`), zero-leak `1 Begin : 1 End` parity across rapid cancellations/interruptions/jumps, slot blending, and `KTDC MNTG` Strict VFS loading. |

### Wave 3 — Linked Anim Layers / Sub-Graphs & Pure-CPU Control Rig VM (`M55-D0.1`..`M55-D1.2`)

| Checkpoint | Req IDs | Primary Files / Targets | Concrete Deliverable & Batch Gate |
|---|---|---|---|
| **M55-D0.1** | `C55-10` | `Engine/Animation/` (`AnimationDefinition.hpp`, `CompiledControllerProgram.hpp`, `ControllerCompiler.cpp`, `PoseVMExecutor_M55Ops.cpp`, `Animator.hpp/.cpp`), [`Engine/Scene/include/Kite/ScriptableEntity.hpp`](../../../Engine/Scene/include/Kite/ScriptableEntity.hpp) | Add `AnimLayerInterfaceDefinition` & `CompiledPoseOpKind::InvokeLinkedLayer`; implement `AnimatorInstanceState::LinkLayerProgram(slotName, subProgram, blendSeconds)` with compile-time `RigSignature` checks, pre-allocated slot buffers, inertialized hot-swaps, and `ScriptableEntity` binding. |
| **M55-D0.2** | `C55-11` | [`Engine/Asset/include/Kite/AssetDSL.hpp`](../../../Engine/Asset/include/Kite/AssetDSL.hpp), `Engine/Animation/` (new `RigGraph.hpp`, `RigGraphCompiler.cpp`, `RigGraphAssetCodec.cpp`), `Engine/Cooker/` (new `RigGraphCooker.hpp/.cpp`) | Register `AssetKind::AnimationRigGraph` (`KTDC RIGG`), define bone/math `RigGraphDefinition` & immutable `RigGraphProgram` (~20 opcodes: `GetBone*`, `SetBone*`, `AimConstraint`, `ParentConstraint`, `TwistDistribute`, `CorrectivePoseDriver`, `TwoBoneIK`, `FABRIK`, `FBIKPelvisConstraint`, `SpringStep`, scalar/vec3/quat math) with static DAG cycle validation. |
| **M55-D1.1** | `C55-11`, `C55-12` | `Engine/Animation/` (new `RigGraphVM.cpp`, `PoseVMExecutor_M55Ops.cpp`, `CompiledControllerProgram.hpp`) | Implement zero-alloc pure-CPU `RigGraphVM::Execute(...)` using worker `PoseEvalScratch` (`<= 4096` op step guard, finite transform sanitization), wire `CompiledPoseOpKind::ExecuteRigGraph` inline inside `PoseVM`, and verify parallel execution on `enkiTS`. |
| **M55-D1.2** | `C55-10`..`C55-12` | `Tests/` (new `Test_M55LinkedLayersAndRigVM.cpp`, `Tests/CMakeLists.txt`) | Add `KiteM55LinkedLayersAndRigVMTests` verifying weapon sub-graph runtime swaps with inertialization, incompatible-rig rejection without crashes, forearm `TwistDistribute` + `CorrectivePoseDriver` math accuracy, and cycle/NaN safety guards. |

### Wave 4 — Animation Studio 3.0 Tooling, `AssetLinter` `A005`–`A008` & Real-Asset Showcase (`M55-E0.1`..`M55-E1.2`)

| Checkpoint | Req IDs | Primary Files / Targets | Concrete Deliverable & Batch Gate |
|---|---|---|---|
| **M55-E0.1** | `C55-13` | [`Editor/UI/include/Kite/AnimationStudioPanel.hpp`](../../../Editor/UI/include/Kite/AnimationStudioPanel.hpp), [`Editor/UI/src/AnimationClipTimeline.cpp`](../../../Editor/UI/src/AnimationClipTimeline.cpp), new `Editor/UI/src/AnimationMontageView.cpp` | Upgrade `AnimationStudioPanel` (`KiteEditorUI`) with **SyncMarker**, **NotifyState** drag-resize interval tracks, **MotionWarpWindow** editor, and **`AnimationMontageView`** section flow/preview playback (`<= 1,000`L/TU). |
| **M55-E0.2** | `C55-13` | [`Editor/UI/src/AnimationControllerGraphView.cpp`](../../../Editor/UI/src/AnimationControllerGraphView.cpp), [`Editor/UI/src/AnimationRigView.cpp`](../../../Editor/UI/src/AnimationRigView.cpp), new `Editor/UI/src/AnimationRigGraphView.cpp` | Add composable `PoseVM` node palette (`EvaluateSlot`, `InvokeLinkedLayer`, `ExecuteRigGraph`, inline IK/Warp, `Save/UseCachedPose`), **`AnimationRigGraphView`** visual bone/math node authoring + constraint viewport gizmos (`<= 1,000`L/TU). |
| **M55-E1.1** | `C55-14` | [`Engine/Cooker/src/AssetLinter_Animation.cpp`](../../../Engine/Cooker/src/AssetLinter_Animation.cpp), [`Engine/Cooker/src/CookGraphBuilder.cpp`](../../../Engine/Cooker/src/CookGraphBuilder.cpp), [`Engine/Cooker/src/ProjectCooker.cpp`](../../../Engine/Cooker/src/ProjectCooker.cpp), `scripts/verify_runtime_export.py` | Wire `KTDC MNTG`/`RIGG` through `CookGraphBuilder` & `ProjectCooker` Strict VFS packaging, implement `AssetLinter` rules **`A005`–`A008`**, and extend `verify_runtime_export.py` Strict VFS animation coverage. |
| **M55-E1.2** | `C55-15` | [`Samples/Sandbox/Content/scenes/Island_Map.kitescene`](../../../Samples/Sandbox/Content/scenes/Island_Map.kitescene), `docs/reviews/M55_ANIMATION_SCORECARD.md`, `docs/reviews/M55_CLOSURE_REPORT.md` | Build/validate real humanoid locomotion showcase in `Island_Map` (SyncGroups + Montage combo + NotifyState + Linked weapon layer + RigGraph twist/FootIK + M45 grass bending), run `500`-actor crowd Release scorecard (`<= 1.25 ms` legacy / `< 2.0 ms` full M55), D3D12+Vulkan regressions, `check_architecture.py` (`0` violations), and archive closure report. |

---

## 3. Canonical Requirement Traceability Matrix (`C55-01`..`C55-15`)

| Req ID | Requirement Summary | Owning Checkpoints | Arch § | Verification Suite | Status |
|---|---|---|---|---|---|
| `C55-01` | Zero-alloc pure-CPU `PoseEvalContext` bridging Scene world queries/LWC targets into `PoseVM` without RHI/Scene/Jolt coupling | `M55-A0.1`, `M55-A1.1`, `M55-A1.2` | §1.1, §2, §4.1 | `KiteM55ComposablePoseVMTests` | Proposed |
| `C55-02` | Conditional & cached `PoseVM` opcodes (`BlendByBool/Int`, `SelectPoseByEnum`, `Save/UseCachedPose`) w/ DAG register reuse & LOD pruning | `M55-A0.2`, `M55-A1.2` | §1.1, §4.1 | `KiteM55ComposablePoseVMTests` | Proposed |
| `C55-03` | Inline procedural `PoseVM` opcodes (`LocomotionWarping`, `FootIK`, `LookAtIK`, `HandIK`, `ChainIK`, `SpringBones`) + M38 ECS fallback parity | `M55-A1.1`, `M55-A1.2` | §1.1, §4.1, §5 | `KiteM55ComposablePoseVMTests`, `KiteM38*` | Proposed |
| `C55-04` | Runtime `SyncGroupRuntime` aligning `SyncMarkerDefinition` intervals across `BlendSpace1D`/`2D` & transitions | `M55-B0.1`, `M55-B1.2` | §1.2, §4.2 | `KiteM55SyncAndMotionWarpTests` | Proposed |
| `C55-05` | Clip/Montage `MotionWarpWindowDefinition` & pure-CPU `MotionWarpSolver` steering root motion with reach caps | `M55-B0.2`, `M55-B1.2` | §1.2, §4.2 | `KiteM55SyncAndMotionWarpTests` | Proposed |
| `C55-06` | Reflected `MotionWarpTargetComponent` (LWC `glm::dvec3` + optional 2-actor paired sync anchors) integrated into `SceneAnimationSystem` | `M55-B1.1`, `M55-B1.2` | §1.2, §4.2 | `KiteM55SyncAndMotionWarpTests` | Proposed |
| `C55-07` | `AssetKind::AnimationMontage` (`KTDC MNTG`), named sections (`JumpToSection`, `SetNextSection`, inertialized jump), & `RootMotionDominance` | `M55-C0.1`, `M55-C0.2`, `M55-C1.2` | §1.3, §4.3 | `KiteM55MontageAndNotifyStateTests` | Proposed |
| `C55-08` | Pose Graph `EvaluateSlot` bytecode opcode blending Montage slot playback cleanly at any stage inside `PoseVM` | `M55-C0.2`, `M55-C1.2` | §1.3, §4.3 | `KiteM55MontageAndNotifyStateTests` | Proposed |
| `C55-09` | Guaranteed `1 Begin : N Tick : 1 End` `AnimationNotifyStateDefinition` window lifecycle wired to `ScriptableEntity` callbacks | `M55-C1.1`, `M55-C1.2` | §1.3, §4.3, §5 | `KiteM55MontageAndNotifyStateTests` | Proposed |
| `C55-10` | `AnimLayerInterfaceDefinition`, `InvokeLinkedLayer`, & zero-alloc `LinkLayerProgram` runtime sub-graph hot-swap | `M55-D0.1`, `M55-D1.2` | §1.4, §4.4 | `KiteM55LinkedLayersAndRigVMTests` | Proposed |
| `C55-11` | `AssetKind::AnimationRigGraph` (`KTDC RIGG`), pure-CPU `RigGraphProgram`, & `RigGraphVM` (~20 bone/constraint/math opcodes) | `M55-D0.2`, `M55-D1.1`, `M55-D1.2` | §1.4, §4.5 | `KiteM55LinkedLayersAndRigVMTests` | Proposed |
| `C55-12` | `ExecuteRigGraph` PoseVM opcode executing deterministic worker-scratch bone rigs safely (`<= 4096` op cap & NaN guards) | `M55-D1.1`, `M55-D1.2` | §1.4, §4.5, §5 | `KiteM55LinkedLayersAndRigVMTests` | Proposed |
| `C55-13` | `AnimationStudioPanel` Montage/NotifyState/SyncMarker/MotionWarp timeline tracks, Linked Layer/RigGraph graph views & gizmos (`<= 1,000`L/TU) | `M55-E0.1`, `M55-E0.2` | §1.5, §2 | `KiteM55*`, manual GUI audit | Proposed |
| `C55-14` | `AssetLinter` `A005`–`A008`, `CookGraph`/`ProjectCooker` `MNTG`/`RIGG` cooking, & Strict VFS `verify_runtime_export.py` parity | `M55-E1.1` | §1.5, §4.6 | `KiteCookerTests`, `verify_runtime_export.py` | Proposed |
| `C55-15` | `500`-actor Release crowd benchmark (`<= 1.25 ms` M38 / `< 2.0 ms` M55), `Island_Map` real humanoid showcase, D3D12+Vulkan & `0` arch violations | `M55-E1.2` | §1.5, §6 | `M55_ANIMATION_SCORECARD.md`, `check_architecture.py` | Proposed |

---

## 4. Verification, Benchmark & Acceptance Gates

All verification commands follow [`GEMINI.md`](../../../GEMINI.md) execution rules:

1. **Architecture & Source Hygiene Gate:**
   - `python scripts/run_with_watchdog.py --inactivity-timeout 120 -- python scripts/check_architecture.py --root .` passes with **`0` violations / `0` allowances** (`Engine/Animation` remains RHI-free, Scene-free, and Physics-free).
   - Every modified/created `.cpp` TU across `Engine/Animation/`, `Engine/Scene/`, and `Editor/UI/` stays `<= 1,000` lines.
2. **CPU Unit & Regression Suites (`Debug` & `Release`):**
   - `python scripts/run_with_watchdog.py --inactivity-timeout 120 -- ctest --test-dir build -C Debug -L cpu -j 8 --output-on-failure`
   - Targeted M38 + M55 parity runs (`KiteM38*` + `KiteM55*`) pass with `0` failures and `0` per-frame heap allocations on the `PoseVM`/`RigGraphVM` hot path.
3. **D3D12 + Vulkan GPU & Skeletal Nanite / RT Refit Parity (`Release` & `Debug`, sequential `-j 1`):**
   - `python scripts/run_with_watchdog.py --inactivity-timeout 120 -- ctest --test-dir build -C Release -L gpu -j 1 -R "M38|M55|VisBuffer|RayTracing"` passes (`<= 64`-DWORD Root Signatures, `0` validation errors in `Debug`).
4. **Strict VFS Export & `500`-Actor Crowd Scorecard:**
   - `python scripts/run_with_watchdog.py --inactivity-timeout 120 -- python scripts/verify_runtime_export.py` passes cleanly including cooked `KTDC SKLG/ANIM/POSE/MNTG/RIGG` payloads.
   - `500`-actor Release crowd benchmark meets `<= 1.25 ms/frame` (M38 baseline) and `< 2.0 ms/frame` (full M55 stack) and is recorded in `docs/reviews/M55_ANIMATION_SCORECARD.md` (with any unrun interactive GUI steps explicitly labeled `NOT RUN`).
