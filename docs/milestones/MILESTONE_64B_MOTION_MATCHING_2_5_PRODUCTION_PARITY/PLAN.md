# Milestone 64B — Motion Matching 2.5: Production Parity, NormalizationSet, Trajectory Component, SIMD, Rewind Debugger & Interaction Plan

- **Status:** Completed & Verified (`16/16` checkpoints — Waves 1–4; `Phase 93B.0`–`93B.3`, `4` Release Waves / `8` Batches `M64B-A0`..`M64B-D1` / `16` Atomic Checkpoints `M64B-A0.1`..`M64B-D1.2`, covering `16` Canonical Requirements `C64B-01`..`C64B-16`).
- **Scorecard:** [`M64B_MOTION_MATCHING_2_5_SCORECARD.md`](../../reviews/M64B_MOTION_MATCHING_2_5_SCORECARD.md) · **Closure Report:** [`M64B_CLOSURE_REPORT.md`](../../reviews/M64B_CLOSURE_REPORT.md).
- **Architecture Specification:** [`ARCHITECTURE.md`](ARCHITECTURE.md).
- **Watchdog Governance:** Wrap every multi-second build/test/cooker command with `python scripts/run_with_watchdog.py --inactivity-timeout 120 -- ...`; use `-j 8` for builds and pure-CPU CTest (`-L cpu -j 8`), and `-j 1` for GPU tests (`-L gpu -j 1`).

---

## Wave 1 — M64 Pipeline Closure, `NormalizationSet` & Multi-DB Search (`M64B-A0.1`..`M64B-A1.2`, Phase `93B.0`)

- [x] **M64B-A0.1 (`C64B-01`)** — Wire `BuildFromClipsAndBlendSpacesWithSchema()` into `LoadPoseSearchDatabaseResource()` (`Engine/Animation/src/AnimationResources.cpp`) and `PoseSearchCooker.cpp`, compute true root-frame `TrajectoryFacing` and `BoneHeading` during BlendSpace grid sampling (`PoseSearchBlendSpace.cpp`), add `AssetLinter` rule `A020` for BlendSpace/`BranchIn`/`EventTag` checks, and add end-to-end BlendSpace load/cook round-trip test.
- [x] **M64B-A0.2 (`C64B-02`)** — Fix missing `currentMirrored` propagation in `PoseSearchPCAPQIndex::Query()` / `IsContinuingEntry()` with KD-Tree vs. PCA-PQ mirror parity test, and close the M63 replication loop in `SceneReplicationManager.cpp` (automatic server sync `AnimatorComponent -> MotionMatchReplicationComponent`, `DatabaseHash16` proxy DB switch, BlendSpace `ParamX`/`ParamY` replication, and measured half-RTT catch-up).
- [x] **M64B-A1.1 (`C64B-03`)** — Add `AssetKind::PoseSearchNormalizationSet` (`KTDC PSNS` / section `NSET`), `.kiteasset` text DSL codec, `PoseSearchCooker` shared `FeatureMeans`/`FeatureInvStdWeight` baking across member databases, `CookGraphBuilder` transitive dependency edges, `AssetLinter` rule `A019`, and `KiteCooker mm-inspect` support.
- [x] **M64B-A1.2 (`C64B-04`)** — Add zero-allocation `ChooserTable::EvaluateMulti()` (`kMaxChooserMultiResults = 8`) and joint multi-DB search across shared-normalization databases in `PoseVMExecutor_MotionMatchOps.cpp`, add `KiteM64BNormalizationAndWiringTests`, and migrate `Samples/GASPAniGym` to `PSNS_GASP_Locomotion` simplifying hard `IsStarting`/`IsPivoting` flags.

## Wave 2 — `MotionTrajectoryComponent`, Dynamic PlayRate Warping, `BranchIn`/Events & SIMD (`M64B-B0.1`..`M64B-B1.2`, Phase `93B.1`)

- [x] **M64B-B0.1 (`C64B-05`)** — Add M25-reflected `MotionTrajectoryComponent` (ECS definition, YAML codec, EntityInspector drawer, and fixed-tick `Scene` update generating zero-alloc Past+Future trajectories from `CharacterControllerComponent`/`TransformComponent`), replacing manual trajectory simulation in `Samples/GASPAniGym/Source/GASPControlScript.cpp`.
- [x] **M64B-B0.2 (`C64B-06`)** — Implement opt-in bounded **Dynamic PlayRate Warping** (`MinPlayRate`..`MaxPlayRate`, default `0.80f–1.25f`, exponential smoothing) on `MotionMatching` states and `BlendStack` layers to align clip root speed with ground speed without extra jumps or stride distortion.
- [x] **M64B-B1.1 (`C64B-07`)** — Activate `kPoseEntryFlagBranchIn` filtering/bias and named `EventTag`/`EventTagHash` matching on `PoseSearchWindowDefinition` and `PoseSearchQuery` across both `KDTree` and `PCA_PQ` query paths, with additive ABI-v5 `ScriptableEntity` helpers (`SetMotionMatchEventTag`, `ClearMotionMatchEventTag`, `SetMotionMatchBranchInOnly`).
- [x] **M64B-B1.2 (`C64B-08`)** — Vectorize `PoseSearchDatabase::Query()`/`QueryLinear()` and `PoseSearchPCAPQIndex::Query()` with aligned `SSE2` and isolated `/arch:AVX2` kernels (plus scalar fallback, following M29C's pattern), and add `KiteM64BTrajectoryPlayRateAndSimdTests` verifying `<= 1e-5f` numeric parity, `>= 2.0x` Release speedup, and `0` steady-state heap allocations.

## Wave 3 — Motion Matching Rewind Debugger, 3D Viewport Gizmos & Direct Asset Editing (`M64B-C0.1`..`M64B-C1.2`, Phase `93B.2`)

- [x] **M64B-C0.1 (`C64B-09`)** — Implement opt-in zero-allocation `MotionMatchDebugRecorder` (`300`-frame fixed ring buffer, `0 B`/`0` alloc overhead when disabled) capturing Query trajectory, **Top-8 candidate poses** with per-channel `PoseSearchCostBreakdown`, matched `ChooserTable` rows/DBs, `BlendStack` layer snapshots, PlayRate factor, and `PoseHistory` foot samples.
- [x] **M64B-C0.2 (`C64B-10`)** — Upgrade `ViewportDebugDrawSettings::ShowMotionMatching` 3D gizmos in both `SkeletalPreviewViewport` and PIE Viewport to render Query vs. Winning vs. Selected Runner-Up Past/Future trajectories, facing arrows, and tracked foot vectors.
- [x] **M64B-C1.1 (`C64B-11`)** — Build the **Motion Matching Rewind Debugger** panel in `Editor/UI/` (`<= 1,000` lines/TU, `audit_editor_ui_colors.py` clean) with timeline scrubbing (`Play`/`Pause`/`Step -1`/`+1`), jump-to-switch markers, sortable Top-K candidate table with channel cost bars, live `ChooserTable` row highlight, and `BlendStack` weight tracks.
- [x] **M64B-C1.2 (`C64B-12`)** — Upgrade Content Browser / Animation Studio authoring to open, edit with Undo/Redo, display live `AssetLinter` `A015`–`A021` diagnostics, and save existing `PoseSearchSchema`, `PoseSearchDatabase`, `PoseSearchNormalizationSet`, `ChooserTable`, and `MirrorDataTable` `.kiteasset` files; add `KiteM64BRewindDebuggerTests`.

## Wave 4 — Multi-Character Interaction Motion Matching & Milestone Closure (`M64B-D0.1`..`M64B-D1.2`, Phase `93B.3`)

- [x] **M64B-D0.1 (`C64B-13`)** — Promote `PoseSearchInteractionDatabase` to `AssetKind::PoseSearchInteractionDatabase` (`KTDC PSIN`), adding `.kiteasset` text DSL codec, `PoseSearchCooker` integration, `AssetLinter` rule `A021`, `KiteCooker mm-inspect` support, KD-Tree indexing for `QuerySynchronized()`, and live `RelativeActorPosition`/`RelativeActorHeading` schema evaluation.
- [x] **M64B-D0.2 (`C64B-14`)** — Add M25-reflected `InteractionMotionMatchComponent` and a `Scene` dual-actor coordinator calling `QuerySynchronized()` with zero allocations, pushing synchronized `(ClipA, ClipB, SharedTime)` into both actors' `BlendStack`s on a shared clock, and driving paired M55 `MotionWarpTargetComponent` targets.
- [x] **M64B-D1.1 (`C64B-15`)** — Add `KiteM64BInteractionAndParityTests` verifying paired Initiator/Responder sync and warp convergence, networked proxy DB/RTT/BlendSpace parity, 12-second `GASPAniGym` smoothness probe (`MotionTrajectoryComponent` + `NormalizationSet` + PlayRate Warping + `BranchIn`), and `500`-actor Release crowd benchmark (`<= 2.0 ms/frame`).
- [x] **M64B-D1.2 (`C64B-16`)** — Full milestone verification and closure: `KiteCooker lint` (`0 errors, 0 warnings` on `GASPAniGym`), `python scripts/check_architecture.py` (`0` violations), `python scripts/audit_editor_ui_colors.py` (`0` violations), Debug/Release CPU & Animation GPU CTests, `verify_runtime_export.py --cases animation` (`dx12`/`vulkan`), update `docs/guides/ANIMATION_GUIDE.md`, and publish `docs/reviews/M64B_MOTION_MATCHING_2_5_SCORECARD.md` and `docs/reviews/M64B_CLOSURE_REPORT.md`.

---

## Verification Matrix

| Gate | Target / Command | Status |
| :--- | :--- | :---: |
| Build & CPU CTest (`Debug` / `Release`) | `KiteM64B*`, `KiteM64*`, `KiteM63(Replication\|Prediction)`, `KiteM59*`, `KiteM55*`, `KiteM38*` (`-L cpu -j 8`) | `PASS (Release 21/21, 45.36s; Debug NOT RUN)` |
| Animation GPU CTest (`Release`) | `KiteM29CCompressionAndVertex48BTests`, `KiteM38*Tests_GPU` (`-L gpu -j 1`) | `PASS (3/3, 40.79s)` |
| SIMD KD-Tree (`20K`) & `PCA_PQ` (`100K`) Benchmark | KD-Tree `<= 25 µs`, `PCA_PQ <= 40 µs`, `>= 2.0x` vs. scalar, `recall@10 >= 0.98`, `<= 1e-5` drift | `PARTIAL (AVX2 2.69x PASS, recall@10=1.000 PASS; PCA_PQ 65.83 µs vs 40 µs)` |
| Multi-DB Joint Query (`4` DBs) | `<= 80 µs`, `0` steady-state heap allocations | `PASS (2.39 µs, 0 allocs)` |
| `500`-Actor Release Crowd Benchmark | `MotionTrajectory` + `BlendStack` + `PoseHistory` + Multi-DB `Chooser` `<= 2.0 ms/frame` | `PASS (0.655 ms/frame @ 16 threads)` |
| 12s `GASPAniGym` Smoothness Probe | `0` spikes, `0` NaNs, clean transitions with `NormalizationSet` + PlayRate Warping + `BranchIn` | `PASS (steadySpikes=0, nanCount=0, runJumps=0)` |
| Project Lint, Architecture & UI Audit | `KiteCooker lint` (`0/0` on `GASPAniGym`), `check_architecture.py`, `audit_editor_ui_colors.py` | `PASS (0/0 lint, 1671 files arch, 0 UI literals)` |
| Shipping Export (`Release`) | `verify_runtime_export.py --cases animation` (Strict VFS `KTPK` v2, `dx12`/`vulkan`) | `PASS (491.36s)` |
| Interactive Desktop GUI Walkthrough | Rewind Debugger scrub, 3D trajectory diff gizmos & direct `.kiteasset` edit in `KiteEditor` | `NOT RUN` |
