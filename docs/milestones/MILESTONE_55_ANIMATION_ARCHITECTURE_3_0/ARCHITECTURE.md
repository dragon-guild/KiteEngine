# Milestone 55 — Animation Architecture 3.0: Composable `PoseVM`, Montage & Sync Groups, Linked Anim Layers & Pure-CPU Control Rig VM

- **Status:** Proposed (`Phase 84.0`–`84.4` — `5` Release Waves / `10` Batches `M55-A0`..`M55-E1` / `20` Atomic Checkpoints `M55-A0.1`..`M55-E1.2`, covering `15` Canonical Requirements `C55-01`..`C55-15`).
- **Baseline:** Post-M19 (`CompiledPoseProgram` Bytecode VM, `ActionLayerRuntime`, `PoseInertializer`), M22 (Animation URO & Ancestor-Closed Bone LOD), [M29](../MILESTONE_29_VIRTUAL_SHADOW_MAPS/ARCHITECTURE.md) (Compute Skeletal Nanite `SKLG`/`SCLU`), [M29C](../MILESTONE_29C_ANIMATION_PERFORMANCE_AND_COMPRESSION/ARCHITECTURE.md) (`KTDC ANIM` quantized clips, `48 B` `SkeletalVertex`, 4-wide/8-wide SSE2/AVX2 SIMD SoA pose math), [M32](../MILESTONE_32_WIND_ENVIRONMENT/ARCHITECTURE.md) (`WindField` drag), [M38](../MILESTONE_38_ANIMATION_SYSTEM_2_0/ARCHITECTURE.md) (`MRPH` CSR Morph Targets, 3-SRV `space6`, `DQS`, `LocomotionWarping`, Look-At/Hand/FABRIK IK, `SpringBoneSolver`, `RuntimeRetargetTable`, `PoseSearchDatabase`), [M40](../MILESTONE_40_EDITOR_UI_ARCHITECTURE_AND_REDESIGN/ARCHITECTURE.md) (`Editor/UI/` `KiteEditorUI`), [M43](../MILESTONE_43_TERRAIN_2_0_AND_INFINITE_WORLD/ARCHITECTURE.md) (LWC `glm::dvec3` `TranslationD`), [M44](../MILESTONE_44_NANITE_2_0_STREAMING_FOLIAGE_TESSELLATION/ARCHITECTURE.md) (Nanite 2.0 `TransientDeformedArena`), [M47](../MILESTONE_47_HARDWARE_RAY_TRACING/ARCHITECTURE.md) (dynamic skeletal BLAS refit), and [M54](../MILESTONE_54_RENDER_AND_MATERIAL_PERFORMANCE_HARDENING/ARCHITECTURE.md) (bindless/aliasing hardening).
- **Scheduling & Handoffs:** Additive, non-breaking architectural evolution atop **M38**. Zero changes to M38's `48 B` `SkeletalVertex`, `48 B/joint` `RHISkinningPalettePool`, `space6` 3-SRV descriptor layout (`58/64` Root DWORD ceiling), `ComputeSkinningArena` (`VisBufferSkeletalSkin.hlsl`), or M47 dynamic BLAS refit. Zero RHI, `Engine/Scene`, or `Jolt/` coupling inside `Engine/Animation`.
- **Execution Plan:** [`PLAN.md`](PLAN.md).

---

## 1. Clean-Slate Architectural Evolution & 5 Resolved Production Gaps

Milestone 38 closed KiteEngine's core runtime deformation, SIMD/compression, IK, Motion Matching, and Skeletal Nanite gaps. However, three architectural seams limit AAA production composability when scaling to complex action/open-world character rigs:

1. **Unified Composable `PoseVM` & Inline Procedural Operators (`C55-01`–`C55-03`):**
   - *Current Gap:* [`CompiledPoseOpKind`](../../../Engine/Animation/include/Kite/CompiledControllerProgram.hpp#L147-L159) contains only 11 coarse pose opcodes (`SampleClip`, `BlendSpace1D/2D`, `BlendTwoPoses`, `BlendLayer*`, `ApplyInertialization`, `ApplyLocalBoneOverride`, `OutputPose`, `RuntimeRetarget`, `MotionMatch`). All procedural operators (`LocomotionWarpingSolver`, `FootIK`, `LookAtIK`, `HandIK`, `ChainIK`, `SpringBoneSolver`) live outside `PoseVM` and execute in a hardcoded post-eval sequence inside [`SceneAnimationSystem.cpp`](../../../Engine/Scene/src/SceneAnimationSystem.cpp) and [`SceneAnimationProceduralIK.cpp`](../../../Engine/Scene/src/SceneAnimationProceduralIK.cpp). Authors cannot place `Additive` weapon recoil, `BlendLayerOverride`, or `ApplyInertialization` *after* IK or reuse intermediate poses across graph branches.
   - *Resolution:* Introduce a zero-alloc, pure-CPU **`PoseEvalContext`** passed from `SceneAnimationSystem` (Level 3) into `AnimatorInstanceState::ExecuteActiveOps` (Level 2), carrying:
     - Optional pure-CPU world callbacks (`ContactTraceFn`, `WindSampleFn`, `CurveSampleFn`),
     - Actor LWC `glm::dvec3` transform, ground velocity, grounded state, and delta-time snapshots,
     - Per-entity IK/Spring/Warp config & runtime state views plus per-frame parameter overrides.
   - Extend `CompiledPoseOpKind` with composable opcodes: `ApplyLocomotionWarping`, `ApplyFootIK`, `ApplyLookAtIK`, `ApplyHandIK`, `ApplyChainIK`, `ApplySpringBones`, `BlendByBool`, `BlendByInt`, `SelectPoseByEnum`, `SaveCachedPose`, `UseCachedPose`, `EvaluateSlot`, `InvokeLinkedLayer`, and `ExecuteRigGraph`.
   - **Zero-Breakage Fallback:** `CompiledControllerProgram::HasInlineProceduralOps()` detects whether a program uses inline procedural opcodes. Legacy M38 controllers (`HasInlineProceduralOps() == false`) execute the existing ECS post-eval pipeline automatically without re-authoring assets.

2. **Sync Groups, Live `SyncMarker` Alignment & Root Motion Warping (`C55-04`–`C55-06`):**
   - *Current Gap:* [`SyncMarkerDefinition`](../../../Engine/Animation/include/Kite/AnimationClip.hpp#L33-L39) already exists in `AnimationClip`, `QuantizedAnimationClip`, [`AnimationAssetCodec.cpp`](../../../Engine/Animation/src/AnimationAssetCodec.cpp), and [`AnimationEditorDocument.hpp`](../../../Engine/Animation/include/Kite/AnimationEditorDocument.hpp#L92-L94), but runtime evaluation in [`PoseVMExecutor.cpp`](../../../Engine/Animation/src/PoseVMExecutor.cpp) never aligns clip phases across markers. Furthermore, [`LocomotionWarping.hpp`](../../../Engine/Animation/include/Kite/LocomotionWarping.hpp) handles continuous locomotion stride/orientation only—there is no target-driven **Motion Warping** for root-motion attacks, ledges, vaults, or paired character interactions.
   - *Resolution:*
     - Implement **`SyncGroupRuntime`** for `BlendSpace1D`, `BlendSpace2D`, and crossfade/inertialized transitions. Named sync groups designate a `Leader` (explicit or highest blend weight) and warp `Follower` clip sample phases dynamically to match normalized `[Marker[i], Marker[i+1]]` intervals (preventing mid-stride leg teleportation/foot popping when blending walk↔run or directional strafes).
     - Add **`MotionWarpSolver`** (`Engine/Animation`) + **`MotionWarpTargetComponent`** (`Engine/Scene` with `glm::dvec3` LWC target transform, warp window IDs, and optional paired actor entity/bone sync handle). During authored clip/montage `MotionWarpWindow` ranges, `MotionWarpSolver` steers translation and yaw root motion smoothly toward dynamic world targets (with reach caps and blend-out curves).

3. **Action Montage System, Duration Notify State Windows & Branching Sections (`C55-07`–`C55-09`):**
   - *Current Gap:* [`ActionLayerRuntime.cpp`](../../../Engine/Animation/src/ActionLayerRuntime.cpp) plays a single linear clip per [`OneShotActionDefinition`](../../../Engine/Animation/include/Kite/AnimationDefinition.hpp#L290-L305), and [`AnimationEventDefinition`](../../../Engine/Animation/include/Kite/AnimationClip.hpp#L21-L31) supports instantaneous point events only. Combat/action gameplay (souls-like combos, charged attacks, parry/cancel windows, hitbox windows) requires branching sections, named Pose Graph slot injection, and stateful `Begin`/`Tick`/`End` windows.
   - *Resolution:*
     - Register **`AssetKind::AnimationMontage`** (`KTDC MNTG`) compiled into immutable **`CompiledMontage`** assets containing named `MontageSection` segments (`StartTime`, `EndTime`, `NextSection`, `Loop`, blend/inertialization settings), weighted `SlotName`, `RootMotionDominance`, and `AnimationNotifyStateDefinition` intervals (`StartTime`, `EndTime`, `NotifyName`, `BranchingPoint`).
     - Extend `ActionLayerRuntime` and add `CompiledPoseOpKind::EvaluateSlot` so Montages inject into any Pose Graph slot (`UpperBody`, `FullBody`, `AdditiveOverlay`, `DefaultSlot`), support live `MontageJumpToSection` / `MontageSetNextSection` / `MontageStop` with Inertialization, and guarantee **100% paired `Begin` → `Tick(normalizedProgress)` → `End`** lifecycle delivery (emitting `End(..., Interrupted=true)` deterministically whenever a montage stops, jumps past a window, or is preempted).

4. **Modular Linked Anim Layers / Sub-Graphs & Lightweight Pure-CPU Control Rig VM (`C55-10`–`C55-12`):**
   - *Current Gap:* [`CompiledControllerProgram`](../../../Engine/Animation/include/Kite/CompiledControllerProgram.hpp#L286) compiles a single monolithic controller per character, forcing weapon/stance/mount sub-graphs into one bloated State Machine. Meanwhile, all bone-level procedural fixes (forearm twist distribution, shoulder corrective poses, mechanical linkages, custom multi-effector rig constraints) require C++ changes because `PoseVM` only operates on whole-pose registers.
   - *Resolution:*
     - Add **`AnimLayerInterfaceDefinition`** + `CompiledPoseOpKind::InvokeLinkedLayer` + **`AnimatorInstanceState::LinkLayerProgram(slotName, subProgram, blendSeconds)`**. Teams author a lightweight base Locomotion Controller once and hot-swap weapon/stance sub-graphs (Sword, Bow, Rifle, Swimming, Mount) at runtime with zero heap allocation on switch, optional Inertialization crossfade, and compile-time `RigSignature` compatibility validation.
     - Add **`AssetKind::AnimationRigGraph`** (`KTDC RIGG`) + **`RigGraphProgram`** + **`RigGraphVM`**: a pure-CPU, zero-alloc **bone- and math-level bytecode VM** (~20 opcodes: `GetBone`, `SetBone`, `AimConstraint`, `ParentConstraint`, `TwistDistribute`, `CorrectivePoseDriver`, `TwoBoneIK`, `FABRIK`, `SpringStep`, `FBIKPelvisConstraint`, scalar/vec3/quat math, `Clamp`, `Remap`, `CurveEval`). Callable inside `PoseVM` via `ExecuteRigGraph` (using M38 `PoseEvalScratch` worker buffers) with deterministic step limits and compile-time cycle rejection.

5. **Animation Studio 3.0 Tooling, `AssetLinter` `A005`–`A008` & Real-Asset Validation (`C55-13`–`C55-15`):**
   - *Current Gap:* Interactive authoring for Montages, Notify States, Sync Markers, Linked Layer interfaces, and Control Rig node graphs does not exist in `Editor/UI/`, and M38 UI hasn't been exercised end-to-end with a real multi-clip humanoid character on `Island_Map`.
   - *Resolution:* Upgrade `Editor/UI/` `AnimationStudioPanel` (`AnimationMontageView.cpp`, `AnimationRigGraphView.cpp`, enhanced `AnimationClipTimeline.cpp` & `AnimationControllerGraphView.cpp`, all `<= 1,000` lines/TU), Cooker `AssetLinter` rules `A005`–`A008`, `KiteM55*` test suites, `500`-actor crowd regression parity, and a verified real humanoid character showcase inside [`Island_Map.kitescene`](../../../Samples/Sandbox/Content/scenes/Island_Map.kitescene).

---

## 2. Layered Module Ownership (`scripts/architecture_rules.json`)

All Milestone 55 additions strictly obey [`scripts/architecture_rules.json`](../../../scripts/architecture_rules.json) (`0` allowances):

| Layer | Module(s) | Owns in M55 | Must Exclude |
|---|---|---|---|
| **Level 0** | `Core`, `SceneData` (`OBJECT`) | `MemoryTelemetryRegistry` `MontagePrograms` / `RigGraphPrograms` telemetry domains; `SectionedBinaryContainer` sections (`MNTG`, `RIGG`, `CTRL` v2 extension). | `RHI`, `Renderer`, `Animation`, `Scene` |
| **Level 1** | `RHI` (`Kite::RHI`) | Unchanged (`space6` 3-SRV ABI, `RHISkinningPalettePool`, `RHIMorphDeltaArena`, and `RHIAccelerationStructure` dynamic BLAS refit work transparently with M55 poses). | `Animation`, `Scene`, `SceneRendering` |
| **Level 2** | `Asset`, `Animation`, `Renderer` (`OBJECT`) | **`Asset`:** `AssetKind::AnimationMontage` & `AssetKind::AnimationRigGraph` in [`AssetDSL.hpp`](../../../Engine/Asset/include/Kite/AssetDSL.hpp) + `AssetRegistry`. **`Animation`:** `PoseEvalContext`, expanded `CompiledPoseOpKind`, `SyncGroupRuntime`, `MotionWarpSolver`, `AnimationMontageDefinition`/`CompiledMontage`, `AnimationNotifyStateDefinition`, `AnimLayerInterfaceDefinition` + `LinkLayerProgram`, `RigGraphProgram`/`RigGraphVM`, backward-compatible `AnimationAssetCodec` extensions. | `RHI` (from `Animation`/`Asset`), `Scene`, `SceneRendering`, `Jolt/` |
| **Level 3** | `Scene` (`OBJECT`) | `MotionWarpTargetComponent` (M25 reflected codec + LWC `glm::dvec3`), `AnimationNotifyStateEvent` dispatch queue, `ScriptableEntity` ABI hooks (`OnAnimationNotifyBegin`/`Tick`/`End`, `MontagePlay`/`JumpToSection`, `LinkAnimLayer`), `SceneAnimationSystem` `PoseEvalContext` wiring + M38 legacy ECS post-eval fallback. | `SceneRendering`, GPU/RHI headers |
| **Level 4** | `SceneRendering` | Unchanged (consumes final palette/morph weights cleanly across Forward+, VSM, VisBuffer Skeletal Nanite `ComputeSkinningArena`, and M47 RT BLAS refit). | `<imgui.h>`, `Editor` |
| **Level 5** | `Cooker`, `Editor/UI` (`KiteEditorUI`), `Editor`, `Runtime`, `Tests` | `MontageCooker`, `RigGraphCooker`, `CookGraphBuilder`/`ProjectCooker` (`KTDC MNTG`/`RIGG` Strict VFS), `AssetLinter` `A005`–`A008`, `AnimationStudioPanel` (`AnimationMontageView`, `AnimationRigGraphView`, timeline SyncMarker/NotifyState/MotionWarp tracks, composable PoseVM graph view, `<= 1,000`L/TU), `KiteM55*` test suites, and `Island_Map` humanoid showcase. | Direct bypass of `AssetSerializer` / `RenderService` |

---

## 3. Data-Flow & Execution Pipeline

```mermaid
flowchart LR
    subgraph Cooked ["Cooked Assets (KTDC Strict VFS)"]
        Clips["KTDC ANIM + SyncMarkers + WarpWindows"]
        Mntg["KTDC MNTG (Montages + NotifyStates)"]
        Rigg["KTDC RIGG (RigGraph Bytecode)"]
        Ctrl["CompiledPoseProgram + AnimLayerInterfaces"]
    end

    subgraph SceneCtx ["Scene Layer Context (Level 3 - No Direct Coupling)"]
        World["PoseEvalContext (LWC Targets, ContactTraceFn, WindSampleFn, MotionWarpTargets)"]
    end

    subgraph PoseVM ["Composable PoseVM (Level 2 - Zero-Alloc Worker Scratch)"]
        Eval["States / BlendSpace + SyncGroups / MotionMatch / CachedPoses / CondBlends"]
        Link["InvokeLinkedLayer + EvaluateSlot (Montage Sections & NotifyState Window)"]
        Proc["Inline Procedural Ops (LocomotionWarping, FootIK, LookAt, HandIK, ChainIK, RigGraphVM, Spring)"]
        Eval --> Link --> Proc
    end

    subgraph Out ["Scene Dispatch & Existing M38/M44/M47 GPU ABI"]
        Notifies["NotifyState Begin/Tick/End + MotionWarp Root Delta -> Script & Physics"]
        Palette["M38 space6 3-SRV Palette/Morph -> Forward+ / Skeletal Nanite / M47 RT BLAS"]
    end

    Clips --> PoseVM
    Mntg --> Link
    Rigg --> Proc
    Ctrl --> PoseVM
    World -.-> Proc
    PoseVM --> Notifies
    Proc --> Palette
```

---

## 4. Detailed Subsystem Contracts (`4.1`–`4.6`)

### 4.1 `PoseEvalContext`, Composable `PoseVM` ABI & M38 Fallback (`M55-A0`..`A1`)
- **Pure-CPU `PoseEvalContext`:** Defined in `Engine/Animation/include/Kite/PoseEvalContext.hpp` with zero Scene/Jolt types:
  - `float FixedDt`, `double ActorWorldTime`,
  - `glm::dvec3 ActorWorldPosD`, `glm::mat4 ActorWorldMatrix`, `glm::vec3 GroundVelocityWorld`, `bool IsGrounded`,
  - Read-only pointers to per-actor runtime configs/states (`FootIKConfig`/`State`, `LookAtIKConfig`, `HandIKConfig`, `ChainIKConfig`, `SpringBoneConfig`/`State`, `LocomotionWarpingConfig`/`State`, `MotionWarpWindowTarget`),
  - Non-owning function pointers / `std::function` views matching `AnimationIKSolver::ContactTraceFn` and `SpringBoneSolver` wind callbacks so `enkiTS` worker threads evaluate inline ops with zero mutexes and zero Scene includes.
- **Expanded `CompiledPoseOpKind`:**
  - Existing `0..10` preserved verbatim (`SampleClip`..`MotionMatch`).
  - Additive opcodes `11..24`: `BlendByBool`, `BlendByInt`, `SelectPoseByEnum`, `SaveCachedPose`, `UseCachedPose`, `EvaluateSlot`, `InvokeLinkedLayer`, `ExecuteRigGraph`, `ApplyLocomotionWarping`, `ApplyFootIK`, `ApplyLookAtIK`, `ApplyHandIK`, `ApplyChainIK`, `ApplySpringBones`.
- **Register Liveness & LOD Pruning:** `ControllerCompiler` lowers the Pose DAG in topological order, computes register liveness (reusing virtual `PoseRegister` slots in `PoseEvalScratch`), propagates `MaxLOD` flags downward, and records `bool HasInlineProceduralOps` on `CompiledControllerProgram`.
- **M38 Compatibility Matrix:**
  - `HasInlineProceduralOps == false`: `SceneAnimationSystem` runs `PoseVM` then M38 ECS post-eval stages (`Warping` → `FootIK` → `LookAt` → `Hand/ChainIK` → `Spring`).
  - `HasInlineProceduralOps == true`: `SceneAnimationSystem` populates `PoseEvalContext` up front and skips redundant ECS post-eval stages for inline-executed operators while still guaranteeing BoneSocket updates and Morph weight extraction.

### 4.2 `SyncGroupRuntime` & Root `MotionWarpSolver` (`M55-B0`..`B1`)
- **Sync Groups:** Clips inside a `BlendSpace1D`, `BlendSpace2D`, or Transition declaring a non-empty `SyncGroupName` register per-clip sorted `SyncMarkerDefinition` timestamps (`AnimationClip::GetSyncMarkers()`). Each tick:
  1. Select `Leader` clip (explicit `SyncGroupRole::Leader`, else highest blend weight >= `0.001f`).
  2. Query Leader's `(markerIndexA, markerIndexB, fractionInInterval)`.
  3. Warp Follower clip time so Follower rests at its matching `(markerIndexA, markerIndexB, fractionInInterval)` interval (`Follower` retains independent root-motion extraction proportional to warped `deltaTime`).
  4. If a Follower lacks a matching marker, degrade gracefully to normalized `[0..1)` phase sync without `NaN` or division by zero.
- **Root Motion Warping:** `MotionWarpSolver` operates over authored `MotionWarpWindow` ranges `[StartTime, EndTime]` on clips/montages mapped to named `WarpTargetName` entries resolved from `MotionWarpTargetComponent` (`glm::dvec3 TargetWorldPosD`, `glm::quat TargetWorldRot`, `bool AllowTranslation`, `bool AllowRotation`, `float MaxWarpSpeed`, optional `PairedTargetEntity` + `PairedTargetBone`). Remaining root-motion integral over `[t, EndTime]` is compared against desired delta to target; smooth curve-weighted steering produces final actor root-motion translation/yaw clamped by physical reach limits.

### 4.3 `AnimationMontage` (`KTDC MNTG`), Slot Composition & Notify State Windows (`M55-C0`..`C1`)
- **`CompiledMontage` & `MontagePlaybackInstance`:**
  - Sections form a lightweight state chain (`Name`, `StartTime`, `EndTime`, `NextSectionName`, `BlendMode`). `MontagePlay`, `MontageJumpToSection`, `MontageSetNextSection`, and `MontageStop` execute deterministically on fixed ticks; jumps optionally capture `PoseInertializer` state to avoid harsh cuts.
  - `SlotName` binds to `CompiledPoseOpKind::EvaluateSlot` inside `PoseVM`; when no montage targets a slot, `EvaluateSlot` acts as a zero-cost pass-through of its `InputPose` pin (`O(1)` register alias).
- **Guaranteed `AnimationNotifyStateDefinition` Lifecycle:**
  - Every `NotifyState` window `[StartTime, EndTime]` tracks `uint64_t ActiveMask` per `MontagePlaybackInstance`.
  - Window entry dispatches `NotifyBegin(MontageHandle, NotifyName, Duration, StringParam/FloatParam/IntParam)`.
  - Every active fixed tick dispatches `NotifyTick(MontageHandle, NotifyName, NormalizedProgress)`.
  - Exit, section jump out of window, montage completion, cancellation, or preemption dispatches `NotifyEnd(MontageHandle, NotifyName, Interrupted)` **strictly once per `NotifyBegin`**, preventing stuck hitboxes or i-frame states in gameplay scripts.

### 4.4 `AnimLayerInterface`, Linked Sub-Graphs & Hot-Swap (`M55-D0`)
- **`AnimLayerInterfaceDefinition`:** Declares named layer slots (e.g., `"LocomotionUpperBody"`, `"WeaponPoseLayer"`), expected parameter bindings (`Speed`, `AimPitch`, `FireTrigger`), and input pose pin contracts.
- **Runtime Linking:** Any `CompiledControllerProgram` implementing a matching `InterfaceName` + `RigSignature` binds to `AnimatorInstanceState::LinkLayerProgram(slotName, subProgram, blendSeconds)` using pre-allocated slot storage inside `AnimatorInstanceState::m_LinkedSlotStates` (capacity bounded at init/program swap; zero per-frame allocations during active gameplay). `InvokeLinkedLayer` executes the linked `CompiledPoseOp` slice inline using the parent's `PoseEvalScratch`, optionally crossfading or inertializing across layer swaps.

### 4.5 Pure-CPU `RigGraphVM` (`KTDC RIGG`) (`M55-D1`)
- **Instruction Set (~20 deterministic opcodes):**
  - *Skeleton I/O:* `GetBoneLocal`, `GetBoneModel`, `SetBoneLocal`, `SetBoneModel`, `PropagateChildrenFK`.
  - *Constraints & Rig Solvers:* `AimConstraint`, `ParentConstraint`, `TwistDistribute` (multi-bone swing-twist decomposition), `CorrectivePoseDriver` (RBF/cone angle weight → curve or bone delta), `TwoBoneIK`, `FABRIK`, `FBIKPelvisConstraint`, `SpringStep`.
  - *Math & Utility:* `MathScalar` (`Add/Mul/Lerp/Smoothstep`), `MathVec3`, `MathQuat` (`Slerp/SwingTwist/FromTo`), `Clamp`, `Remap`, `CurveEval`.
- **Compile & Execution Guarantees:**
  - Static SSA/DAG validation at compile/`AssetLinter` time rejects cycles, unknown bone names (with optional `AllowMissingOptional` flag), and `MaxOps > 4096`.
  - Runtime `RigGraphScratch` reuses `PoseEvalScratch` arenas on `enkiTS` worker threads; `ExecuteRigGraph` applies a hard instruction budget guard (`4096` ops/instance) and finite-value sanitization (`glm::all(glm::isfinite(...))`).

### 4.6 Cooker `AssetLinter` Rules (`A005`–`A008`) & Binary Formats (`M55-E1`)
- `A005` *(Error)*: `AnimationMontage` (`MNTG`) contains overlapping section loops with invalid `NextSection` target, missing clip reference, or invalid `NotifyState` (`EndTime <= StartTime`).
- `A006` *(Error)*: `AnimLayerInterface` / `InvokeLinkedLayer` references mismatched `RigSignature` or missing required parameter slot without fallback pose.
- `A007` *(Error)*: `AnimationRigGraph` (`RIGG`) contains cyclic bone dependencies, missing required rig bones, or unsupported/out-of-bounds VM instruction indices.
- `A008` *(Warning)*: BlendSpace `SyncGroup` mixes clips whose `SyncMarkerDefinition` counts/names diverge (`> 0` clips missing group markers -> falls back to normalized phase sync) or `RigGraphVM` op count exceeds performance budget (`> 512` ops/actor).

---

## 5. Error Handling, Determinism & Fallback Matrix

| Failure / Edge Case | Required Behavior |
|---|---|
| `SyncGroup` follower clip missing expected `SyncMarker` | Falls back smoothly to normalized `[0..1)` phase matching; logs single diagnostic warning in Editor/Linter without frame hitch or NaN. |
| Montage stopped, interrupted, or jumped out of an active `NotifyState` window | Deterministically emits `NotifyEnd(..., Interrupted = true)` in the exact same tick before clearing active window state (`1 Begin : 1 End` invariant). |
| `LinkLayerProgram` called with incompatible `RigSignature` or null sub-program | Rejects swap cleanly (returns `false` + diagnostic), retains previous linked layer or falls back to `InvokeLinkedLayer` default input pose pass-through. |
| `RigGraphVM` produces non-finite transform or exceeds instruction guard | Clamps/aborts current node, preserves pre-node input bone transforms, records `RuntimeDiagnostic` once without crashing crowd batch. |
| Legacy M38 controller lacks inline procedural ops | `HasInlineProceduralOps == false` routes automatically through M38 ECS post-eval pipeline (`0` behavioral regression). |

---

## 6. Performance Budgets & Explicit Non-Goals

- **Crowd & Runtime Budgets:**
  - M38 baseline preservation: `500`-actor crowd with M55 inactive stays `<= 1.25 ms/frame` Release (no regression vs M38's `1.1778 ms/frame` baseline).
  - Active M55 stack (`PoseVM` inline IK + `SyncGroup` + `Montage` + `LinkedLayer` + `RigGraphVM` <= 64 ops): `< 2.0 ms/frame` across `500` LOD-tiered actors in Release on `enkiTS`, **`0` heap allocations/frame** on the evaluation hot path.
  - GPU & TU constraints: `+0` Root DWORDs (`<= 64` D3D12 ceiling), `<= 1,000` lines per `.cpp` TU across `Engine/Animation`, `Engine/Scene`, and `Editor/UI`.
- **Explicit Non-Goals:**
  - `XPBD` cloth / soft-body garment & strand hair simulation remain out of scope (handled in a future Physics/Simulation milestone).
  - Multi-track Cinematic Sequencer timelines (camera/audio/actor cuts) remain separate from Animation Runtime (`M55` covers gameplay Montages/NotifyStates only).
  - GPU Neural/ML Deformers and external LiveLink / MetaHuman RigLogic facial middleware remain out of scope.
