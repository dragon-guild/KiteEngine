# Milestone 64 — Motion Matching 2.0, Chooser Tables, PoseHistory, BlendStack & Traversal Systems

- **Status:** Planned (`0/20` checkpoints — `Phase 93.0`–`93.4`, `5` Release Waves / `10` Batches `M64-A0`..`M64-E1` / `20` Atomic Checkpoints `M64-A0.1`..`M64-E1.2`, covering `20` Canonical Requirements `C64-01`..`C64-20`; **Waves 1–4 Core Delivery**, **Wave 5 Advanced UE5.5 Extensions schedulable post-core**).
- **Baseline:** Post-M38 (`PoseSearchDatabase`, `MotionMatch`, `LocomotionWarping`), Post-M55 (`PoseVM`, `AnimationMontage`, `MotionWarpSolver`, Linked Anim Layers, `RigGraphVM`), Post-M58 (3-Mode Animation Studio), Post-M59 (`State Alias`, `Conduit`, Sub-FSM, visual `PoseVM`), Post-M61 (`SoundCue`, Surface SFX), and Post-M63 (`Engine/Network`, `NetworkIdentityComponent`).
- **Primary Outcome:** Upgrade KiteEngine's Motion Matching stack to **UE5.4/5.5 GASP feature parity**:
  1. Configurable **`PoseSearchSchema`** (`Past + Future` trajectory + bone position/velocity channels) & **`PoseHistory`** `PoseVM` node.
  2. Multi-clip **`MotionMatching BlendStack`** (4–8 concurrent crossfading layers with `PoseInertializer` overflow fallback), **`PoseSearchWindow`** metadata, **`InterruptMode`**, and **`MirrorDataTable`**.
  3. **`AssetKind::ChooserTable`** (`KTDC CHSR`) multi-column selection asset for databases, clips, and montages.
  4. **Root Motion Steering + Orientation/Stride Warping + Foot Locking**, **Viewport Trajectory/Cost Debugger**, and `AssetLinter` `A015`–`A018`.
  5. **`GASPAniGym` AAA Showcase** (Chooser Locomotion + Traversal/Parkour + ALS-style Upper-Body Weapon Overlay).
  6. **Wave 5 Advanced UE5.5 Extensions (`Phase 93.4`, schedulable follow-up inside M64):** BlendSpaces inside `PoseSearchDatabase`, PCA + Product Quantization (`IVF-PQ`) for `> 50,000`-pose DBs, Multi-Character Interaction Motion Matching (`PoseSearchInteraction`), and Networked Motion Matching Replication over M63.
- **Scope Boundary & Hard Constraints:**
  - Zero `RHI`, `Engine/Scene`, `Jolt`, or `<imgui.h>` leakage into `Engine/Animation`.
  - Zero steady-state heap allocations during `Query()`, `BlendStack` stepping, `PoseHistory` recording, or `ChooserTable` evaluation.
  - Preserve `KITE_SCRIPT_ABI_VERSION == 5` (additive non-virtual helpers only).
  - Backward-compatible `.kiteasset` DSL and `KTDC POSE` v1/v2 deserialization (existing M38/M55/M59 assets and tests stay green).
  - All new `.cpp` translation units `<= 1,000` lines.
- **Execution Plan:** [`PLAN.md`](PLAN.md).

---

## 1. Motivation & Architectural Gap Analysis vs. UE5.4/5.5 GASP

Following the initial `GASPAniGym` Wave 1 Motion Matching rollout (`2816f7fc`, `b0eea6cf`, `2d5513bc`), live visual comparison against UE5 GASP exposed **five structural gaps** that cannot be solved by parameter tuning alone:

1. **Single Flat Database vs. Chooser-Driven Multi-Database Selection:** Packing all 75 clips (`Idle`, `Turn`, `Walk`, `Run`, `Sprint`, `Sprint_Turn_180`, `Pivot`) into one flat `PSDB_GASP_Stand` causes medium-speed running turns to jump erratically between `Sprint_Turn_180` (low crouch lean) and `Walk_Loop_F` (upright stride).
2. **Future-Only Trajectory Schema:** `PoseSearchDatabase` currently hardcodes 27 features with **future-only** horizons (`+0.3s, +0.6s, +1.0s`). Without **past trajectory** (`-0.4s, -0.2s`), `Start`, `Loop`, `Stop`, and `Pivot` clips share nearly identical future segments and cannot be reliably disambiguated.
3. **Single-Clip Inertializer vs. Multi-Clip `BlendStack`:** Keeping only 1 active clip + 1 `PoseInertializer` works for isolated pose transitions, but rapid consecutive switches across large phase differences accumulate offset overshoot. UE5 GASP keeps **2–4+ clips evaluating simultaneously** in a `BlendStack` with smooth crossfades.
4. **Capsule Yaw vs. Turn-Clip Conflict:** Rotating `TransformComponent::Rotation` immediately in script while querying a 90°/180° turn causes the query to flip back to "straight ahead" mid-turn, canceling the turn animation and snapping upright. Root Motion Steering paired with Orientation/Stride Warping keeps capsule heading and clip motion aligned.
5. **Manual Script Pose Velocity History:** Computing `LeftFootVel` / `RightFootVel` / `PelvisVel` in gameplay scripts duplicates bone tracking, risks 1-frame staleness, and complicates multi-character setups. A native `PoseHistory` node inside `PoseVM` records post-BlendStack transforms directly.

---

## 2. Core Data Contracts (`Engine/Animation`)

### 2.1 `AssetKind::PoseSearchSchema` (`KTDC PSSC`)

A text-first `.kiteasset` asset defining the feature layout shared by one or more `PoseSearchDatabase` assets:

- **Schema Channels (`PoseSearchChannelDef`):**
  - `TrajectoryPosChannel`: configurable list of sample offsets in seconds (default UE5-style **Past + Future**: `[-0.4, -0.2, +0.2, +0.4, +0.8]`).
  - `TrajectoryFacingChannel`: matching heading sample offsets in seconds.
  - `BonePositionChannel`: bone name + local frame origin (e.g., `pelvis`, `foot_l`, `foot_r`, `hand_l`, `hand_r`).
  - `BoneVelocityChannel`: bone name + clamped finite-difference step (`dtVel`).
  - `BoneHeadingChannel`: optional forward axis heading for upper-body/interaction matching.
  - `PhaseChannel`: optional cyclic gait phase hint.
- **Weighting & Normalization Modes:**
  - `Weight` (scalar per channel), `MinStdDevFloor` (prevents tiny-variance Z-score explosions), and optional `NormalizationMode` (`BoundedZScore` default, or `PhysicalUnits` for direct meter / m/s / rad costs).
- **Backward Compatibility:** Legacy `PoseSearchDatabase` assets omitting `schemaRef` automatically synthesize an inline M38-compatible 27-dim future-only schema so existing `KTDC POSE` v1 blobs and `Test_M38RuntimeRetargetAndMotionMatch` continue unchanged.

### 2.2 `PoseHistory` `PoseVM` Node (`CompiledPoseOpKind::RecordPoseHistory`)

- Fixed-capacity, zero-allocation **ring buffer** stored per `AnimatorInstanceState` (default `1.5s` history @ `30 Hz` = `45` snapshots, configurable per node).
- Records post-`BlendStack` local/character-space transforms for schema-referenced bones plus root trajectory samples (world-space XZ delta & yaw when provided via `PoseEvalContext` or `CharacterController`).
- Exposes analytical readback for `PoseSearchQuery` (`BuildQueryFromPoseHistory`) so gameplay scripts only submit **predicted future trajectory** and never compute noisy foot finite differences manually.

### 2.3 `PoseSearchWindow` Clip Metadata & `MirrorDataTable`

- **`PoseSearchWindow` (stored directly in `.kiteasset` `AnimationClip` text metadata, zero `.animbin` format change):**
  - `BlockTransition` — forbids Motion Matching from cutting into or out of critical frames (e.g., airborne apex, mid-pivot plant).
  - `ModifyCost` — additive `CostBias` applied inside `[StartTime, EndTime]` (negative to favor entry frames, positive to discourage idle tails).
  - `BranchIn` — marks valid entry/re-entry windows for `Start` / `Pivot` / `Traversal` clips.
- **Per-Clip Database Metadata:** `CostBias`, `LoopOverride`, `MirrorPolicy` (`OriginalOnly`, `MirroredOnly`, `Both`), and `DatabaseTags` (e.g., `Walk`, `Run`, `Start`, `Pivot`, `Stop`).
- **`MirrorDataTableDefinition` (`.kiteasset`):**
  - Symmetric bone mapping (`*_l <-> *_r` auto-rule + explicit overrides), `MirrorAxis` (`X` / `Y` / `Z`), and sign-flip flags for local quaternions and translations.
  - Supports **compile-time mirrored indexing** inside `PoseSearchDatabase` (50% fewer exported animations required) and **O(boneCount) runtime mirroring** inside `BlendStack` sampling.

### 2.4 `MotionMatching BlendStack` & `InterruptMode`

- **Fixed-Size Concurrent Layer Stack (`MaxBlendStackLayers = 8`, default active cap `4`):**
  - Each `BlendStackLayer` stores: `DbClipIndex`, `ProgramClipIndex`, `SampleTime`, `PlayRate`, `Mirrored`, `BlendInDuration`, `BlendElapsed`, `Weight`, `IsLooping`, and `ChannelKeyCursor` / `CurveKeyCursor` bank.
  - When Motion Matching selects a new clip/pose, the previous top layer stays alive and **continues advancing its playback clock** while the new layer smoothly fades in (`SmoothStep` / `Quintic` curve, `0.20–0.35s`).
  - Normalized recursive blending evaluates active layers in stack order into the output pose register.
  - **Overflow Fallback:** When all `MaxBlendStackLayers` slots are occupied during rapid spam switching, the oldest lowest-weight layer is retired cleanly via `PoseInertializer` capture — guaranteeing bounded CPU/memory and C¹ continuity.
- **`InterruptMode` Policy:**
  - `ForceInterrupt` — always switch when cost improves past hysteresis.
  - `InterruptOnDatabaseChange` — immediate switch when `ChooserTable` selects a new database (`Walk -> Run`, `Stand -> Crouch`); stay locked during matching database clips unless `CostThreshold` triggers.
  - `InterruptOnCostThreshold` — switch only if `bestCost < continuingCost * ratio - margin`.
  - `NeverInterruptDuringBlockWindow` — respects active clip `PoseSearchWindow::BlockTransition`.
- **Per-Channel Cost Breakdown Telemetry (`PoseSearchCostBreakdown`):**
  - Stores `TotalCost`, `PastTrajectoryCost`, `FutureTrajectoryCost`, `PoseCost`, `VelocityCost`, `ContinuingBias`, `WindowBias`, and `ActiveLayerCount` for live debugging.

### 2.5 `AssetKind::ChooserTable` (`KTDC CHSR`)

A text-first `.kiteasset` multi-column decision table matching UE5 `CHT_PoseSearchDatabases`:

- **Input Columns (`ChooserColumnDef`):** `Bool`, `Int` / `Enum`, `FloatRange` (`[Min, Max]`), `GameplayTag` (exact/hierarchy match), and `ObjectValid` (optional runtime context check).
- **Output Type:** `PoseSearchDatabase`, `AnimationClip`, `AnimationMontage`, or nested `ChooserTable`.
- **Rows (`ChooserRowDef`):** Ordered predicate cells + output asset ref + optional `Priority` / `ResultCostBias`.
- **Runtime Evaluation:** Compiled to flat contiguous POD span in `KTDC CHSR`; evaluates in `O(rows)` with **zero heap allocations** inside `PoseVM` (`CompiledPoseOpKind::SelectByChooser`) or via ABI-v5 `ScriptableEntity::EvaluateChooser(...)`.
- **Cooker Reachability:** `CookGraphBuilder` scans all `ChooserTable` output refs so referenced databases, clips, and montages are always included in `KTPK` v2 packages.

---

## 3. Root Motion Steering, Locomotion Warping & Editor Debugger

- **Root Motion Steering:** Optional mode on `CharacterControllerComponent` / `MotionMatch` that drives horizontal displacement from the `BlendStack`'s blended root motion delta while applying bounded angular steering toward player wish direction (`SteeringMaxYawRateDegPerSec`), eliminating capsule-vs-turn-clip fighting.
- **Warping & Foot Lock Pipeline:** Connects `MotionMatch BlendStack` output -> `RecordPoseHistory` -> `ApplyLocomotionWarping` (M38 Orientation Warping `±45°`, Stride Warping, Foot Locking) -> `ApplyFootIK` -> `OutputPose`.
- **Viewport Trajectory & Cost Debugger (`ShowMotionMatching`):** M24 `ViewportDebugDrawSettings` channel drawing:
  - Query **Past Trajectory** (cyan), Query **Future Trajectory** (amber/green),
  - Matched Clip **Past/Future Trajectory** (blue/magenta),
  - Active `BlendStack` layer weights & time bars,
  - Live `PoseSearchCostBreakdown` bar chart inside `AnimationStudioPanel`.
- **Authoring UI (`Editor/UI`):** Schema channel editor, `ChooserTable` spreadsheet editor, `PoseSearchWindow` timeline markers on `AnimationClipTimeline`, and `MirrorDataTable` Bone-Pair Auto-Mapper.
- **`AssetLinter` Rules (`A015`–`A018`):**
  - `A015`: `PoseSearchSchema` invalid/duplicate sample offsets or missing skeleton bone.
  - `A016`: `PoseSearchDatabase` schema mismatch, empty clip list, or out-of-range `PoseSearchWindow`.
  - `A017`: `ChooserTable` unreachable/duplicate row, dangling output ref, or cyclic nested chooser.
  - `A018`: `MirrorDataTable` missing mirrored bone pair or asymmetric chain warning.
- **Headless CLI (`Tools/KiteCooker`):** `mm-inspect` (prints schema dims, per-feature stdDevs, looping/non-looping breakdown, mirror counts, window counts) and `chooser-inspect` (prints columns, rows, and test-query resolution).

---

## 4. `GASPAniGym` AAA Reference Showcase (Wave 4)

- **Locomotion (`CHT_GASP_Locomotion`):** Splits monolithic `PSDB_GASP_Stand` into focused gait databases:
  - `PSDB_GASP_Idle` (idle + subtle shifts / turn-in-place),
  - `PSDB_GASP_Walk` (walk start/loop/stop/arcs),
  - `PSDB_GASP_Run` (run start/loop/stop/pivots/arcs),
  - `PSDB_GASP_Sprint` (sprint start/loop/stop/turns),
  - `PSDB_GASP_Crouch` (crouch idle/start/loop/stop).
- **Traversal / Parkour (`CHT_GASP_Traversal`):** 3D obstacle scanner (`Hurdle`, `Vault`, `Mantle`, `Climb` assets from `UE_GASP_Export`) -> Chooser selects clip by obstacle height/depth/speed -> M55 `MotionWarping` snaps hand/foot contact targets onto geometry edges.
- **ALS-Style Upper-Body Weapon Overlay:** Ports Lyra Pistol/Rifle pose layers, VFX, decals, and M61 audio atop GASP via `BlendLayerOverride` + `EvaluateSlot` + `ApplyHandIK`, blending upper-body overlay weight to `0.0` automatically during traversal.

---

## 5. Wave 5 — Advanced UE5.5 Extensions *(Schedulable Follow-Up / `Phase 93.4`)*

These four UE5.5 features are **tracked explicitly inside Milestone 64** so the architecture leaves clean seams from Day 1, and can be executed immediately after Waves 1–4 or scheduled on their own branch/release boundary without rewriting core contracts:

1. **BlendSpaces Inside `PoseSearchDatabase` (`M64-E0.1`):**
   - Allows `PoseSearchDatabase` clip entries to reference `BlendSpace1D` / `BlendSpace2D` assets in addition to `AnimationClip`.
   - Samples a configurable parameter grid `(paramX, paramY, time)` during `KTDC POSE` v2 cooking, storing `(EntryFlag::BlendSpace, ParamX, ParamY)` metadata so `BlendStack` layers evaluate live interpolated BlendSpaces when matched.
2. **PCA Dimensionality Reduction & Product Quantization (`IVF-PQ`) for `> 50,000`-Pose DBs (`M64-E0.2`):**
   - Optional `SearchIndexMode::PCA_PQ` alongside exact `SearchIndexMode::KDTree` (default for `< 20,000` poses; already `47 µs` @ `4,800` poses).
   - Projects normalized feature vectors onto principal components retaining `>= 97%` variance, partitions with coarse K-Means centroids (IVF), and encodes residuals via 8-bit sub-vector codebooks (PQ) for Asymmetric Distance Computation (ADC), keeping RAM compact and query latency `< 80 µs` at `100,000+` poses.
3. **Multi-Character / Interaction Motion Matching (`M64-E1.1`, UE5.5 `PoseSearchInteraction`):**
   - Extends `PoseSearchSchema` with `InteractionRole` and paired-actor relative transform/heading channels.
   - Performs synchronized dual-actor database search choosing matched `(ActorA_Clip, ActorB_Clip, SharedTime)` pairs for paired takedowns, vault assists, or grappling, feeding M55 paired-bone `MotionWarpTargetComponent` targets and shared `BlendStack` clocks.
4. **Networked Motion Matching Replication (`M64-E1.2`, M63 Integration):**
   - Adds a compact **`12 B` replicated POD state** (`DatabaseHash: u32`, `ClipIndex: u16`, `QuantizedTimeMs: u16`, `Flags: u8 [Mirrored, InterruptMode]`, `BlendDurationMs: u8`, `Sequence: u16`) over M63 `NetworkIdentityComponent` / `PropertyFlags::Replicated`.
   - Simulated proxies skip local KD-tree/PQ searches and feed replicated selections directly into `BlendStack`, keeping bandwidth minimal (`< 120 B/s` per character on change) while preserving smooth crossfades across packet jitter.

---

## 6. Data Flow & Performance Budgets

```mermaid
flowchart LR
    subgraph Input ["Gameplay / Network Input"]
        CMD["Predicted Future Trajectory & Tags"]
        NET["Optional M63 Replicated State (12 B)"]
    end

    subgraph Authoring ["Assets (.kiteasset -> KTDC)"]
        SCHEMA["PoseSearchSchema (PSSC)"]
        DB["PoseSearchDatabases (POSE v2)"]
        CHSR["ChooserTable (CHSR)"]
        MIR["MirrorDataTable"]
    end

    subgraph Runtime ["Engine/Animation (Zero-Alloc PoseVM)"]
        HIST["RecordPoseHistory (1.5s Ring)"]
        SELECT["ChooserTable -> Active DB"]
        SEARCH["PoseSearch Query (KD-Tree / PCA-PQ)"]
        STACK["BlendStack (4-8 Layers + Inertial Fallback)"]
        WARP["Steering + LocomotionWarping + FootIK"]
    end

    subgraph Debug ["Editor / Diagnostics"]
        VDBG["Viewport Trajectory & Cost Overlay"]
        LINT["AssetLinter A015-A018"]
    end

    CMD --> SELECT
    HIST --> SEARCH
    SCHEMA --> DB
    CHSR --> SELECT
    DB --> SEARCH
    MIR --> DB
    MIR --> STACK
    SELECT --> SEARCH
    SEARCH --> STACK
    NET -.-> STACK
    STACK --> HIST
    STACK --> WARP
    SEARCH -.-> VDBG
    STACK -.-> VDBG
```

| Metric | Target Budget (Release) |
| :--- | :--- |
| KD-Tree Query (`< 20K` poses, exact) | `<= 60 µs` / query |
| `PCA_PQ` Query (`100K` poses, Wave 5) | `<= 80 µs` / query |
| `ChooserTable` Evaluation (`<= 64` rows) | `<= 2 µs`, `0` heap allocs |
| `BlendStack` + `PoseHistory` Evaluation | `<= 2.5 ms` total @ `500` actors |
| Steady-State Runtime Heap Allocs (`Query` / `Step`) | `0` allocs |
| Replicated State Payload (Wave 5, M63) | `12 B` / transition |
| New `.cpp` Translation Unit Size | `<= 1,000` lines / TU |
