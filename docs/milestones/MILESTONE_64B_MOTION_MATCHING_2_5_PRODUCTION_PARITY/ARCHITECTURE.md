# Milestone 64B — Motion Matching 2.5: Production Parity, NormalizationSet, Trajectory Component, SIMD, Rewind Debugger & Interaction

- **Status:** Planned (`0/16` checkpoints — `Phase 93B.0`–`93B.3`, `4` Release Waves / `8` Batches `M64B-A0`..`M64B-D1` / `16` Atomic Checkpoints `M64B-A0.1`..`M64B-D1.2`, covering `16` Canonical Requirements `C64B-01`..`C64B-16`).
- **Baseline:** Post-M64 (`PoseSearchSchema`, `PoseHistory`, `BlendStack`, `ChooserTable`, `MirrorDataTable`, `PoseSearchBlendSpace`, `PoseSearchPCAPQIndex`, `PoseSearchInteractionDatabase`, `ReplicatedMotionMatchState`) plus post-M64 `GASPAniGym` polish (`DeadBlend`, `OffsetRootBone`, `PelvisSpring`, `FootRoll`, `UsePredictiveRootMotionSteering`).
- **Primary Outcome:** Close all remaining gaps between KiteEngine's Motion Matching 2.0 and **UE5.4/5.5+ production Motion Matching** across 4 waves:
  1. M64 Wave 5 pipeline closure (BlendSpace-in-PSDB loader/cooker/facing, PCA-PQ mirror parity, full M63 replication loop) plus **`AssetKind::PoseSearchNormalizationSet` (`KTDC PSNS`)** and Multi-DB `ChooserTable` joint search.
  2. Engine-level **`MotionTrajectoryComponent`** (ECS), **Dynamic PlayRate Warping**, active **`BranchIn` and PoseSearch Event Tag** queries (UE5.5), and **SIMD (`SSE2`/`AVX2` + scalar fallback)** acceleration for KD-Tree and `PCA_PQ`.
  3. Zero-allocation **`MotionMatchDebugRecorder`** (`5–10s` ring buffer with Top-K candidate comparison), **3D Viewport Trajectory/Pose-Match Gizmos**, a **Motion Matching Rewind Debugger** UI panel in `KiteEditor`, and direct Content Browser authoring/editing of M64/M64B `.kiteasset` files.
  4. End-to-end **Multi-Character Interaction Motion Matching** (`AssetKind::PoseSearchInteractionDatabase` `KTDC PSIN`, `InteractionMotionMatchComponent` + `Scene` coordinator + paired M55 `MotionWarpTargetComponent`) and integrated `GASPAniGym` parity showcase + Shipping export verification.
- **Scope Boundary & Hard Constraints:**
  - Zero `RHI`, `Engine/Scene`, `Jolt`, or `<imgui.h>` leakage into `Engine/Animation`.
  - Zero steady-state heap allocations in `Query()`, `QueryMulti()`, `ChooserTable::EvaluateMulti()`, `PoseSearchPCAPQIndex::Query()`, `MotionTrajectoryComponent` updates, and `MotionMatchDebugRecorder::Record()`.
  - Preserve `KITE_SCRIPT_ABI_VERSION == 5` (additive non-virtual helpers only) and `SDK::Version == 1`.
  - Backward-compatible `.kiteasset` DSL and `KTDC POSE` v1/v2 deserialization (all existing M38/M55/M59/M64 assets and tests stay green).
  - All new `.cpp` translation units `<= 1,000` lines; Editor UI strictly complies with `scripts/audit_editor_ui_colors.py`.
- **Execution Plan:** [`PLAN.md`](PLAN.md).

---

## 1. Gap Audit & Motivation (Post-M64 vs. UE5.4/5.5+ Production)

A post-M64 audit of `Engine/Animation`, `Engine/Cooker`, `Engine/Scene`, `Editor/UI`, and `Samples/GASPAniGym` identified seven concrete gaps preventing full UE5.4/5.5+ production parity:

1. **Per-DB Isolated Normalization & Single-DB Chooser Override:** Each `PoseSearchDatabase` currently computes its own `m_FeatureMeans` and `m_FeatureInvStdWeight` across only its own clips (`PoseSearchDatabase.cpp`), and `EvaluateChooserDatabaseOverrides()` (`PoseVMExecutor_MotionMatchOps.cpp`) selects a single active database override. Without a UE5-style `UPoseSearchNormalizationSet` and multi-DB joint query, costs are not comparable across split databases, forcing gameplay scripts to maintain brittle state flags (`IsStarting`, `IsPivoting`).
2. **BlendSpace-in-PSDB Loader/Cooker Wiring Gap:** Although `PoseSearchBlendSpace.cpp` implements `BuildFromClipsAndBlendSpacesWithSchema()` and `PoseSearchAssetCodec.cpp` decodes `BlendSpace` blocks, both `LoadPoseSearchDatabaseResource()` (`AnimationResources.cpp`) and `PoseSearchCooker.cpp` still invoke `BuildFromClipsWithSchema()`. Additionally, BlendSpace grid feature sampling hardcodes `(0, 1)` for `TrajectoryFacing` and `BoneHeading`, and `ApplyReplicatedMotionMatchState()` omits `ParamX`/`ParamY`.
3. **`PoseSearchPCAPQIndex` Mirror Bug & Scalar-Only Kernels:** `PoseSearchPCAPQIndex::Query()` checks `IsContinuingEntry(entry, currentClipIndex, currentTime)` without propagating `currentMirrored` (unlike the KD-Tree path), and all L2 distance / ADC lookup loops in `PoseSearchDatabase.cpp` and `PoseSearchPCAPQIndex.cpp` execute as scalar loops with no `SSE2`/`AVX2` SIMD vectorization.
4. **Incomplete M63 Networked Replication Loop:** `SceneReplicationManager.cpp` receives the compact `12 B` trailer and calls `ApplyReplicatedMotionMatchState(mm.GetState(), 0.0f)` with hardcoded zero RTT, lacks automatic server-side synchronization from `AnimatorComponent` into `MotionMatchReplicationComponent`, and does not resolve `DatabaseHash16` to switch the active database on simulated proxies.
5. **Script-Bound Trajectory Prediction, Missing PlayRate Warping & Inactive `BranchIn`/Event Tags:** Trajectory simulation currently lives inside `GASPControlScript.cpp` rather than a reusable ECS `MotionTrajectoryComponent`. Locomotion lacks bounded Dynamic PlayRate Warping to close small clip-vs-ground speed gaps without stride distortion or extra jumps. Finally, `kPoseEntryFlagBranchIn` is recorded on `PoseSearchEntry` but unused during `Query()`, and UE5.5 PoseSearch Event Tag queries are not yet supported.
6. **No Frame-Scrubbable Rewind Debugger or Direct Asset Editing:** `AnimationStudioPoseSearchTools.cpp` displays live current-frame telemetry only, and `AnimationStudioM64Tools.cpp` provides draft-only creation cards. Production tuning requires a frame-scrubbable **Rewind Debugger** with Top-K candidate comparison, 3D trajectory comparison gizmos (query vs. winner vs. runner-up), live `ChooserTable` row highlighting, and direct Content Browser open/edit/Undo/lint/save workflows.
7. **Standalone `PoseSearchInteractionDatabase`:** `PoseSearchInteraction.cpp` currently exists as an unindexed linear-scan library covered only by unit tests, without a `.kiteasset` DSL codec, cooker, linter rule, active `RelativeActorPosition`/`RelativeActorHeading` schema population, or `Scene` dual-actor synchronization coordinator.

---

## 2. Core Data Contracts & Runtime Extensions (`Engine/Animation` & `Engine/Scene`)

### 2.1 BlendSpace-in-PSDB & PCA-PQ Parity (`M64B-A0.1`..`M64B-A0.2`)

- **Loader & Cooker Wiring:** Route both `LoadPoseSearchDatabaseResource()` (`AnimationResources.cpp`) and `PoseSearchCooker::CookPoseSearchDatabaseBinary()` through `BuildFromClipsAndBlendSpacesWithSchema()` whenever `def.BlendSpaces` is non-empty.
- **Root-Frame Facing & Heading Sampling:** During BlendSpace grid sampling in `PoseSearchBlendSpace.cpp`, compute true root-frame `TrajectoryFacing` and `BoneHeading` deltas from the evaluated blended transforms rather than hardcoding `(0, 1)`.
- **PCA-PQ Mirror Parity:** Propagate `currentMirrored` through `PoseSearchPCAPQIndex::Query()` and `IsContinuingEntry()` so continuing-pose hysteresis behaves identically between `KDTree` and `PCA_PQ` on mirrored clips.

### 2.2 `AssetKind::PoseSearchNormalizationSet` (`KTDC PSNS`, `M64B-A1.1`)

- **Container Format:** `KTDC` domain `'P','S','N','S'`, section `'N','S','E','T'` (`SchemaVersion = 1`).
- **Text DSL Fields:** `id`, `name`, `skeletonRef`, `compatibilitySignature`, `schemaRef`, and ordered `Database { ref: "..." }` entries.
- **Shared Normalization Contract:** At cook/load time, computes unified `FeatureMeans[kMaxPoseSearchFeatureDim]` and `FeatureInvStdWeight[kMaxPoseSearchFeatureDim]` across the union of all member databases (weighted by sample count, respecting schema `MinStdDev` floors and `NormalizationMode`). Member databases referencing the same `NormalizationSet` store features normalized against the identical mean/std vector so distance costs are strictly comparable across databases.

### 2.3 Multi-DB `ChooserTable` (`EvaluateMulti`) & Joint Query (`M64B-A1.2`)

- **Fixed-Capacity Multi-Result Struct:** `ChooserMultiEvalResult` (`kMaxChooserMultiResults = 8u`, strictly zero heap allocations) returns all matching rows ordered by descending `Priority`, each carrying `(ResultKind, ResultAssetIndex, ResultAssetRef, ResultCostBias)`.
- **Joint Query Semantics:** `PoseVMExecutor_MotionMatchOps.cpp` evaluates `ChooserTable::EvaluateMulti()` when configured for multi-DB mode, queries every returned `PoseSearchDatabase` sharing the same `NormalizationSet`, applies each row's `ResultCostBias` and `ContinuingPoseBias`, and selects the global minimum-cost pose. Existing single-result `Evaluate()` remains unchanged for backward compatibility.

### 2.4 `MotionTrajectoryComponent` (ECS, `Engine/Scene`, `M64B-B0.1`)

- **M25-Reflected Component:** Registered in `SceneComponentCodecs` / `EntityInspector` with configurable past/future horizons (`PastOffsets`, `FutureOffsets`), ground acceleration/braking deceleration, max turn rate, strafe-mode facing policy, and optional AI/manual velocity override.
- **Zero-Allocation Update:** Reads `CharacterControllerComponent` (or `TransformComponent` linear/angular velocity when no controller is attached), simulates smooth kinematic future samples respecting velocity reversal and turn-rate limits, merges past samples from `PoseHistoryBuffer` when available, and submits the resulting `PoseSearchQuery` directly to `AnimatorComponent` inside the fixed-tick phase.

### 2.5 Dynamic PlayRate Warping (`M64B-B0.2`)

- **Opt-In Bounded Warping:** Adds `EnablePlayRateWarping`, `MinPlayRate` (default `0.80f`), `MaxPlayRate` (default `1.25f`), and `PlayRateSmoothRate` to `MotionMatching` state / `AnimatorInstanceState` configuration.
- **Behavior:** Computes the ratio between desired/actual ground horizontal speed and the matched clip's local root-motion speed, clamps to `[MinPlayRate, MaxPlayRate]`, and exponentially smooths the active `BlendStack` layer `Speed` factor. Falls back cleanly to `1.0f` when clip speed is near zero or during non-locomotion states.

### 2.6 `BranchIn` & PoseSearch Event Tag Queries (UE5.5, `M64B-B1.1`)

- **Window Metadata Extension:** Extends `PoseSearchWindowDefinition` with optional `EventTag` (string) and precomputed `EventTagHash` (`uint64_t` FNV-1a). Preserves existing text-first `.kiteasset` files with zero breaking changes.
- **Active Query Support:** Extends `PoseSearchQuery` with `BranchInOnly`, `BranchInCostBias`, `DesiredEventTagHash`, `EventTimeWindow`, and `EventCostWeight`. Both `KDTree` and `PCA_PQ` paths filter/bias `kPoseEntryFlagBranchIn` entries and apply event-tag matching bonuses without heap allocations.
- **Script ABI Compatibility:** Exposes additive non-virtual helpers on `ScriptableEntity` (`SetMotionMatchEventTag`, `ClearMotionMatchEventTag`, `SetMotionMatchBranchInOnly`) preserving `KITE_SCRIPT_ABI_VERSION == 5`.

### 2.7 SIMD Query Kernels (`SSE2` / `/arch:AVX2` + Scalar Fallback, `M64B-B1.2`)

- **Aligned Padded Layout:** Pads internal normalized feature rows to 16/32-byte alignment and multiples of 8 floats (max `kMaxPoseSearchFeatureDim == 64`).
- **Isolated Dispatch (M29C Pattern):** Implements scalar fallback plus `SSE2` and isolated `/arch:AVX2` translation units for:
  - Masked/unmasked L2 squared distance in `PoseSearchDatabase::Query()` and `QueryLinear()`.
  - Coarse centroid L2 distance and residual ADC lookup accumulation in `PoseSearchPCAPQIndex::Query()`.
- **Parity Requirement:** Max numeric drift `<= 1e-5f` vs. scalar reference across all tested schemas and dimensions.

### 2.8 Full M63 Networked Motion Matching Loop (`M64B-A0.2`)

- **Server Auto-Sync:** Fixed-tick replication prep automatically packs `AnimatorComponent`'s active Motion Matching state (`DatabaseHash16`, `ClipIndex`, `QuantizedTimeMs`, `BlendDurationMs`, `Flags`, `Sequence`) plus quantized BlendSpace `(ParamX, ParamY)` into `MotionMatchReplicationComponent` when changed.
- **Simulated Proxy Catch-Up:** `SceneReplicationManager.cpp` passes the connection's measured half-RTT (`rttSeconds * 0.5f`) into `ApplyReplicatedMotionMatchState()`. On receipt, the proxy resolves `DatabaseHash16` against the controller's compiled database table (switching the active DB override when needed) and pushes the replicated clip/BlendSpace/time straight into `BlendStack` without running any local pose search.

---

## 3. Motion Matching Rewind Debugger, 3D Gizmos & Direct Authoring (`Editor/UI`)

### 3.1 `MotionMatchDebugRecorder` (`M64B-C0.1`)

- **Zero-Overhead When Disabled:** Single branch guard; `0 B` recorded and `0` heap allocations when inactive.
- **Opt-In Fixed Ring Buffer:** Stores `300` frames (`~5–10s` depending on tick rate) of fixed-size POD records capturing:
  - Query Past/Future trajectory samples & `EventTagHash` / `BranchInOnly` flags.
  - **Top-8 candidate poses** (entry index, DB hash/index, clip index, sample time, mirrored flag, BlendSpace params, `PoseSearchCostBreakdown` including `PastTrajectoryCost`, `FutureTrajectoryCost`, `PoseCost`, `VelocityCost`, `ContinuingBias`, `WindowBias`, `EventCost`).
  - Matched `ChooserTable` row indices & queried database list.
  - Active `BlendStack` layer snapshots (`DbClipIndex`, `Time`, `Weight`, `Speed`, `Mirrored`, `IsBlendSpace`).
  - Active `PlayRate` warp factor and `PoseHistory` foot positions/velocities.

### 3.2 3D Viewport Trajectory & Pose-Match Gizmos (`M64B-C0.2`)

- Extends `ViewportDebugDrawSettings::ShowMotionMatching` across both `SkeletalPreviewViewport` and PIE Viewport to render:
  - **Query Past/Future trajectory** curves & facing arrows.
  - **Winning pose Past/Future trajectory** and facing arrows.
  - **Selected Runner-Up candidate** (picked in the Rewind Debugger table) overlaid for instant visual diffing.
  - Tracked bone velocity/position vectors (`foot_l`, `foot_r`, `pelvis`).

### 3.3 Motion Matching Rewind Debugger Panel (`M64B-C1.1`)

- Focused `Editor/UI` panel (`<= 1,000` lines/TU, adhering strictly to `EditorTheme` tokens and `audit_editor_ui_colors.py`):
  - **Timeline Scrubber:** `Play`, `Pause`, `Step -1`, `Step +1`, jump-to-next-clip-switch markers, and live/recorded indicator.
  - **Sortable Top-K Candidate Table:** Side-by-side per-channel cost breakdown bars comparing the winning pose against runner-ups so engineers immediately see why clip A beat clip B.
  - **Chooser & BlendStack Tracks:** Highlights the exact active row(s) in the queried `ChooserTable`, displays active `BlendStack` layer weights over time, and shows PlayRate warping & `BlockTransition` windows.

### 3.4 Direct Content Browser Asset Authoring (`M64B-C1.2`)

- Upgrades draft-only M64 cards (`AnimationStudioM64Tools.cpp`) so double-clicking or opening any `PoseSearchSchema`, `PoseSearchDatabase`, `PoseSearchNormalizationSet`, `ChooserTable`, or `MirrorDataTable` `.kiteasset` file from Content Browser opens the live document with Undo/Redo, inline `AssetLinter` diagnostics (`A015`–`A021`), and atomic save.

---

## 4. Multi-Character Interaction Motion Matching (`UE5.5` End-to-End)

### 4.1 `AssetKind::PoseSearchInteractionDatabase` (`KTDC PSIN`, `M64B-D0.1`)

- **Container Format:** `KTDC` domain `'P','S','I','N'`, section `'P','S','I','N'` (`SchemaVersion = 1`).
- **Text DSL & Tooling:** Adds `.kiteasset` text codec (`AnimationAssetCodec`), cooker integration (`PoseSearchCooker`), `AssetLinter` rule `A021`, and `KiteCooker mm-inspect` output for paired Initiator/Responder databases.
- **Indexing & Schema Wiring:** Replaces linear scan in `PoseSearchInteractionDatabase::QuerySynchronized()` with a KD-Tree over normalized `(ActorBRelPos, ActorBRelHeading, ActorAVel, ActorBVel, Phase)` samples, and wires `PoseSearchChannelKind::RelativeActorPosition` / `RelativeActorHeading` inside `PoseSearchDatabase` schema evaluation.

### 4.2 `InteractionMotionMatchComponent` & `Scene` Coordinator (`M64B-D0.2`)

- M25-reflected ECS component binding an Initiator entity, optional target Responder entity, and interaction database reference.
- Fixed-tick `Scene` coordinator calls `QuerySynchronized()` with zero heap allocations, pushes matched `(ActorA_Clip, ActorB_Clip, SharedTime)` onto both actors' `BlendStack`s on a shared clock, and writes paired M55 `MotionWarpTargetComponent` targets for synchronized contact alignment (e.g., paired vault assist, takedown, handshake).

---

## 5. `AssetLinter` Rules (`A019`–`A021`), Data Flow & Performance Budgets

### 5.1 New `AssetLinter` Diagnostics (Preserving `A001`–`A018`)

| Code | Target Asset | Validation Checks |
| :---: | :--- | :--- |
| `A019` | `PoseSearchNormalizationSet` | Missing/mismatched `SkeletonRef` or `SchemaRef`, duplicate or missing member DB refs, incompatible signature across member DBs, empty database list. |
| `A020` | `PoseSearchDatabase` (BlendSpace / `BranchIn`) | Invalid BlendSpace bounds/grid resolution, missing BlendSpace point clip, invalid `BranchIn` window time range, unknown `EventTag` format. |
| `A021` | `PoseSearchInteractionDatabase` | Missing Initiator/Responder clip ref, mismatched skeleton signatures, zero/invalid shared duration, invalid `SampleRate`, duplicate `PairId`. |

### 5.2 Architecture Data Flow

```mermaid
flowchart LR
    subgraph Input ["ECS & Network Inputs"]
        MTC["MotionTrajectoryComponent (Past+Future)"]
        NET["M63 Replicated State (12B + BS Params + RTT)"]
        INTC["InteractionMotionMatchComponent (Paired Actors)"]
    end

    subgraph Assets ["Cooked Assets (KTDC)"]
        NSET["PoseSearchNormalizationSet (PSNS)"]
        DB["PoseSearchDatabases (POSE v2 + BSPR + PQPQ)"]
        CHSR["ChooserTable (CHSR EvaluateMulti)"]
        PSIN["PoseSearchInteractionDatabase (PSIN)"]
    end

    subgraph Runtime ["Engine/Animation (Zero-Alloc)"]
        HIST["RecordPoseHistory (1.5s Ring)"]
        MULTI["Multi-DB Chooser Selection"]
        SIMD["SIMD Query (KD-Tree / PCA-PQ + BranchIn/Event)"]
        STACK["BlendStack + PlayRate Warping + DeadBlend"]
        WARP["OffsetRootBone + LocomotionWarping + IK"]
    end

    subgraph Debug ["Editor/UI Diagnostics"]
        REC["MotionMatchDebugRecorder (300 Frames, Top-8)"]
        REW["Rewind Debugger Panel"]
        GIZ["3D Viewport Trajectory Gizmos"]
    end

    MTC --> MULTI
    HIST --> SIMD
    CHSR --> MULTI
    NSET --> DB
    DB --> SIMD
    MULTI --> SIMD
    SIMD --> STACK
    NET -.-> STACK
    INTC --> PSIN
    PSIN --> STACK
    STACK --> HIST
    STACK --> WARP
    SIMD -.-> REC
    MULTI -.-> REC
    STACK -.-> REC
    REC -.-> REW
    REC -.-> GIZ
```

### 5.3 Performance Budgets (Release Targets)

| Metric | Target Budget (Release) |
| :--- | :--- |
| SIMD KD-Tree Query (`20K` poses) | `<= 25 µs` (`>= 2.0x` vs. scalar) |
| SIMD `PCA_PQ` Query (`100K` poses) | `<= 40 µs` (`>= 2.0x` vs. scalar, `recall@10 >= 0.98`) |
| Multi-DB Joint Query (`4` DBs via `NormalizationSet`) | `<= 80 µs`, `0` heap allocs |
| `500`-Actor Release Crowd (`MotionTrajectory` + `BlendStack` + `PoseHistory` + Multi-DB `Chooser`) | `<= 2.0 ms/frame` |
| `MotionMatchDebugRecorder` Disabled Overhead | `0 B` / `0` allocs |
| `MotionMatchDebugRecorder` Enabled Steady-State Allocs | `0` heap allocs |
| New `.cpp` Translation Unit Size | `<= 1,000` lines / TU |
