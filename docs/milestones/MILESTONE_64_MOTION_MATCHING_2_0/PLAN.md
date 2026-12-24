# Milestone 64 — Motion Matching 2.0, Chooser Tables, PoseHistory, BlendStack & Traversal Systems Plan

- **Status:** Completed & Verified (`20/20` checkpoints — `Phase 93.0`–`93.4`, `5` Release Waves / `10` Batches `M64-A0`..`M64-E1` / `20` Atomic Checkpoints `M64-A0.1`..`M64-E1.2`; interactive `KiteEditor` GUI walkthrough `NOT RUN`).
- **Scope Split:**
  - **Waves 1–4 (`M64-A0.1`..`M64-D1.2`, `16` checkpoints):** Core UE5.4/5.5 GASP Motion Matching architecture, Chooser Tables, Editor Debugger, and `GASPAniGym` Locomotion + Traversal + Weapon Overlay showcase.
  - **Wave 5 (`M64-E0.1`..`M64-E1.2`, `4` checkpoints — *Schedulable Follow-Up / Phase 93.4*):** BlendSpaces inside `PoseSearchDatabase`, PCA + Product Quantization (`IVF-PQ`), Multi-Character Interaction Motion Matching, and M63 Networked Motion Matching Replication.
- **Architecture Specification:** [`ARCHITECTURE.md`](ARCHITECTURE.md).
- **Watchdog Governance:** Wrap every multi-second build/test/cooker command with `python scripts/run_with_watchdog.py --inactivity-timeout 120 -- ...`; use `-j 8` for builds and pure-CPU CTest (`-L cpu -j 8`), and `-j 1` for GPU tests (`-L gpu -j 1`).

---

## Wave 1 — `PoseSearchSchema` (Past+Future), `PoseHistory`, `PoseSearchWindow` & `MirrorDataTable` (`M64-A0.1`..`M64-A1.2`, Phase `93.0`)

- [x] **M64-A0.1 (`C64-01`)** — Add `AssetKind::PoseSearchSchema` (`PoseSearchSchemaDefinition` in `Engine/Animation`), `.kiteasset` text codec, `KTDC PSSC` serialization, configurable Past+Future trajectory horizons (default `[-0.4, -0.2, +0.2, +0.4, +0.8]`), configurable bone pos/vel/heading/phase channels, and `BoundedZScore` / `PhysicalUnits` weighting modes. Keep legacy schema-less `PoseSearchDatabase` assets backward-compatible.
- [x] **M64-A0.2 (`C64-02`)** — Add `CompiledPoseOpKind::RecordPoseHistory` (`PoseHistory` `PoseVM` node) backed by a fixed-capacity, zero-alloc `1.5s` ring buffer per `AnimatorInstanceState` recording post-`BlendStack` bone transforms/velocities and root trajectory history, plus `BuildQueryFromPoseHistory` helper.
- [x] **M64-A1.1 (`C64-03`)** — Add text-first `PoseSearchWindow` metadata (`BlockTransition`, `ModifyCost`, `BranchIn`) on `AnimationClipDefinition`, per-clip `CostBias`/`DatabaseTags`/`MirrorPolicy` on `PoseSearchDatabaseDefinition`, `MirrorDataTableDefinition` (symmetric L↔R bone map + runtime pose mirror helper), and `KTDC POSE` v2 cooker/reader preserving v1 deserialization.
- [x] **M64-A1.2 (`C64-04`)** — Add `KiteM64MotionMatchingCoreTests` verifying schema round-trip, Past+Future disambiguation (`Start` vs `Loop` vs `Stop` vs `Pivot`), `PoseHistory` zero-alloc recording, `PoseSearchWindow` cost/block filtering, `MirrorDataTable` L↔R symmetry, and `KTDC POSE` v1/v2 parity.

## Wave 2 — Multi-Clip `BlendStack`, `InterruptMode`, Cost Breakdown & `ChooserTable` (`M64-B0.1`..`M64-B1.2`, Phase `93.1`)

- [x] **M64-B0.1 (`C64-05`)** — Upgrade `MotionMatching` runtime in `Engine/Animation` with a fixed-capacity **`BlendStack`** (`4–8` concurrent active layers advancing in parallel with `SmoothStep`/`Quintic` crossfades, per-layer mirror flag, and `PoseInertializer` fallback on stack overflow). Keep M38/M55/M59 tests green.
- [x] **M64-B0.2 (`C64-06`)** — Implement `InterruptMode` (`ForceInterrupt`, `InterruptOnDatabaseChange`, `InterruptOnCostThreshold`, `NeverInterruptDuringBlockWindow`) and zero-alloc `PoseSearchCostBreakdown` telemetry (`PastTrajectory`, `FutureTrajectory`, `Pose`, `Velocity`, `ContinuingBias`, `WindowBias`, `ActiveLayerCount`).
- [x] **M64-B1.1 (`C64-07`)** — Add `AssetKind::ChooserTable` (`ChooserTableDefinition`, `KTDC CHSR`), multi-column predicate matching (`Bool`, `Int`/`Enum`, `FloatRange`, `GameplayTag`, `ObjectValid`), zero-alloc runtime evaluator, `CompiledPoseOpKind::SelectByChooser`, additive ABI-v5 `ScriptableEntity::EvaluateChooser`, and `CookGraphBuilder` transitive dependency tracking.
- [x] **M64-B1.2 (`C64-08`)** — Add `KiteM64BlendStackAndChooserTests` covering concurrent `BlendStack` continuity (max per-frame joint delta under rapid direction reversal), overflow inertialization fallback, `BlockTransition` enforcement, `ChooserTable` evaluation parity/zero-alloc, and Strict VFS `KTPK` v2 loading.

## Wave 3 — Root Motion Steering, Warping, Viewport Debugger, Editor UI & Linter (`M64-C0.1`..`M64-C1.2`, Phase `93.2`)

- [x] **M64-C0.1 (`C64-09`)** — Wire optional **Root Motion Steering** (clip root delta base + bounded angular steering toward wish direction) on `CharacterControllerComponent` / `SceneCharacterBridge` into `BlendStack` -> `RecordPoseHistory` -> M38 `ApplyLocomotionWarping` (Orientation Warping `±45°`, Stride Warping, Foot Locking) -> `ApplyFootIK`.
- [x] **M64-C0.2 (`C64-10`)** — Add M24 `ViewportDebugDrawSettings` `ShowMotionMatching` overlay rendering Query Past/Future vs. Matched Clip Past/Future trajectories, and add live `BlendStack` layer bars + `PoseSearchCostBreakdown` panel inside `Editor/UI/` `AnimationStudioPanel`.
- [x] **M64-C1.1 (`C64-11`)** — Add Editor authoring panels for `PoseSearchSchema` channels, `ChooserTable` multi-column spreadsheet editing, `PoseSearchWindow` markers on `AnimationClipTimeline`, and `MirrorDataTable` bone-pair auto-mapper (all new `.cpp` TUs `<= 1,000` lines, respecting `audit_editor_ui_colors.py`).
- [x] **M64-C1.2 (`C64-12`)** — Implement `AssetLinter` diagnostics `A015`–`A018` (`PoseSearchSchema`, `PoseSearchDatabase`, `ChooserTable`, `MirrorDataTable`) and headless `KiteCooker mm-inspect` / `chooser-inspect` CLI subcommands, covered by `KiteM64SteeringAndToolingTests`.

## Wave 4 — `GASPAniGym` AAA Showcase: Locomotion, Traversal & Weapon Overlay (`M64-D0.1`..`M64-D1.2`, Phase `93.3`)

- [x] **M64-D0.1 (`C64-13`)** — Migrate `Samples/GASPAniGym` to `CHT_GASP_Locomotion` selecting split gait DBs (`PSDB_GASP_Idle`, `Walk`, `Run`, `Sprint`, `Crouch`) with shared Past+Future `PoseSearchSchema`, `PoseHistory`, `BlendStack`, and Root Motion Steering. Pass 12-second smoothness probe (`0` steady-state jumps, smooth 90°/180° turns/pivots).
- [x] **M64-D0.2 (`C64-14`)** — Implement **Traversal / Parkour** in `GASPAniGym`: 3D obstacle scanner (`Hurdle`, `Vault`, `Mantle`, `Climb` from `UE_GASP_Export`), `CHT_GASP_Traversal` selection by height/depth/speed, and M55 `MotionWarping` contact alignment.
- [x] **M64-D1.1 (`C64-15`)** — Port **ALS-style Upper-Body Weapon Overlay** (Lyra Pistol/Rifle + VFX + Decals + M61 Audio) onto GASP via `BlendLayerOverride` + `EvaluateSlot` + `ApplyHandIK`, blending overlay weight cleanly to `0` during traversal.
- [x] **M64-D1.2 (`C64-16`)** — Verify core Waves 1–4 end-to-end: `KiteCooker lint` (`0 errors, 0 warnings` on `GASPAniGym`), `500`-actor Release crowd benchmark (`<= 2.5 ms/frame`), `python scripts/check_architecture.py` (`0` violations), and update `docs/guides/ANIMATION_GUIDE.md` with `PoseSearchSchema`, `PoseHistory`, `BlendStack`, `ChooserTable`, and Traversal authoring docs.

## Wave 5 — Advanced UE5.5 Extensions *(Schedulable Follow-Up / Phase `93.4`)*

- [x] **M64-E0.1 (`C64-17`)** — **BlendSpaces Inside `PoseSearchDatabase`:** Support `BlendSpace1D` / `BlendSpace2D` references inside `PoseSearchDatabase`, cook sampled `(paramX, paramY, time)` entries into `KTDC POSE` v2, and evaluate interpolated BlendSpaces natively inside `BlendStack` layers.
- [x] **M64-E0.2 (`C64-18`)** — **PCA & Product Quantization (`IVF-PQ`) for `> 50,000`-Pose DBs:** Add optional `SearchIndexMode::PCA_PQ` (`>= 97%` variance PCA + coarse IVF centroids + 8-bit ADC codebook) alongside exact `KDTree` default, verifying `< 80 µs` query latency and recall accuracy on a synthetic `100,000`-pose benchmark.
- [x] **M64-E1.1 (`C64-19`)** — **Multi-Character / Interaction Motion Matching (`PoseSearchInteraction`):** Extend `PoseSearchSchema` with paired-actor relative transform/heading channels and `InteractionRole`, add dual-actor synchronized query returning `(ActorA_Clip, ActorB_Clip, SharedTime)`, and connect to M55 paired-bone `MotionWarpTargetComponent`.
- [x] **M64-E1.2 (`C64-20`)** — **Networked Motion Matching Replication (M63) & Milestone Closure:** Add compact `12 B` replicated Motion Matching state over M63 `NetworkIdentityComponent` with simulated-proxy `BlendStack` catch-up (zero redundant client searches), run `verify_runtime_export.py --cases animation`, and publish `docs/reviews/M64_MOTION_MATCHING_SCORECARD.md` and `docs/reviews/M64_CLOSURE_REPORT.md`.

---

## Verification Matrix

| Gate | Target / Command | Status |
| :--- | :--- | :---: |
| Build & CPU CTest (`Release`) | `KiteM64*`, `KiteM63(Replication\|Prediction)`, `KiteM59*`, `KiteM55*`, `KiteM38*` (`-L cpu -j 8`) | PASS (`17/17`) |
| Animation GPU CTest (`Release`) | `KiteM29CCompressionAndVertex48BTests`, `KiteM38*Tests_GPU` (`-L gpu -j 1`) | PASS (`3/3`, `16.88s`) |
| 12s `GASPAniGym` Smoothness Probe | `0` steady-state jumps, smooth 90°/180° turns/pivots via `BlendStack` | PASS (`5/5` DBs, `0` spikes, `0` NaNs, `maxPelvis=0.141m`) |
| `500`-Actor Crowd Benchmark | Release `BlendStack` + `PoseHistory` + `Chooser` `<= 2.5 ms/frame` | PASS (`0.561 ms/frame` 16-bone canonical; `3.862 ms/frame` 90-bone UEFN stress) |
| `100K`-Pose `PCA_PQ` Benchmark (Wave 5) | `<= 80 µs` avg query latency, verified recall vs exact linear | PASS (`46.97 µs`, `dim 32->15`, `var=0.978`, `recall@10=1.000`, `1.24 MB`, `build=786.7 ms`) |
| Project Lint & Architecture Audit | `KiteCooker lint` (`0` errors/warnings), `check_architecture.py` (`0` violations), `audit_editor_ui_colors.py` | PASS (`0/0` lint on 134 reachable, `1657` files arch PASS, `0` UI color violations) |
| Shipping Export (`Release`, Wave 5) | `verify_runtime_export.py --cases animation` (Strict VFS `KTPK` v2) | PASS (`dx12`/`vulkan`/`MNTG`/`RIGG`, `60.78s`) |
| Interactive Desktop GUI Walkthrough | Live `ChooserTable`, Trajectory Overlay & `GASPAniGym` Play test in `KiteEditor` | `NOT RUN` |
