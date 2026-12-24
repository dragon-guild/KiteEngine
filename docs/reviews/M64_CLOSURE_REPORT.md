# Milestone 64 — Motion Matching 2.0, Chooser Tables & Traversal Closure Report

- **Milestone:** M64 (`Phase 93.0`–`93.4`) — Motion Matching 2.0, Chooser Tables, `PoseHistory`, `BlendStack` & Traversal Systems
- **Status:** **Completed & Verified (`20/20` checkpoints — Waves 1–5)** — interactive `KiteEditor` GUI walkthrough **`NOT RUN`**
- **Date:** 2026-12-25
- **Scorecard:** [`M64_MOTION_MATCHING_SCORECARD.md`](M64_MOTION_MATCHING_SCORECARD.md)
- **Plan / Architecture:** [`PLAN.md`](../milestones/MILESTONE_64_MOTION_MATCHING_2_0/PLAN.md) · [`ARCHITECTURE.md`](../milestones/MILESTONE_64_MOTION_MATCHING_2_0/ARCHITECTURE.md)

## Delivered Capabilities (Waves 1–5)

1. **Wave 1 — `PoseSearchSchema`, `PoseHistory`, `PoseSearchWindow` & `MirrorDataTable` (`Phase 93.0`, `4/4`)**
   - Added `AssetKind::PoseSearchSchema` (`KTDC PSSC`) with configurable Past+Future trajectory horizons (`[-0.4, -0.2, +0.2, +0.4, +0.8]`), bone position/velocity/heading/phase channels, and `BoundedZScore`/`PhysicalUnits` weighting.
   - Added zero-alloc `PoseHistory` `PoseVM` node (`1.5s` ring buffer per actor) with minimal ancestor-chain FK and `PopulateQueryFromHistory`.
   - Added text-first `PoseSearchWindow` clip metadata (`BlockTransition`, `ModifyCost`, `BranchIn`), `MirrorDataTable` L↔R symmetry helper, and `KTDC POSE` v2 (backward-compatible with v1).
2. **Wave 2 — Multi-Clip `BlendStack`, `InterruptMode`, Cost Breakdown & `ChooserTable` (`Phase 93.1`, `4/4`)**
   - Upgraded Motion Matching runtime with fixed-capacity `BlendStack` (`4–8` concurrent layers, `SmoothStep`/`Quintic` crossfades, per-layer mirror flag, `PoseInertializer` overflow fallback).
   - Implemented `MotionMatchInterruptMode` and zero-alloc `PoseSearchCostBreakdown` telemetry.
   - Added `AssetKind::ChooserTable` (`KTDC CHSR`), multi-column predicate matching, zero-alloc runtime evaluator, `CompiledPoseOpKind::SelectByChooser`, additive ABI-v5 `ScriptableEntity::EvaluateChooser`, and `CookGraphBuilder` transitive dependencies.
3. **Wave 3 — Root Motion Steering, Viewport Debugger, Editor UI & Linter (`Phase 93.2`, `4/4`)**
   - Wired optional Root Motion Steering into `BlendStack` -> `RecordPoseHistory` -> M38 `ApplyLocomotionWarping` -> `ApplyFootIK`.
   - Added `ShowMotionMatching` viewport trajectory/cost overlay and live `BlendStack` layer bars in `AnimationStudioPanel`.
   - Added authoring panels for `PoseSearchSchema`, `ChooserTable`, `PoseSearchWindow`, and `MirrorDataTable`.
   - Added `AssetLinter` diagnostics `A015`–`A018` and headless `KiteCooker mm-inspect` / `chooser-inspect` CLI commands.
4. **Wave 4 — `GASPAniGym` AAA Showcase: Locomotion, Traversal & Weapon Overlay (`Phase 93.3`, `4/4`)**
   - Migrated `Samples/GASPAniGym` to `CHT_GASP_Locomotion` selecting split gait DBs (`Idle`, `Walk`, `Run`, `Sprint`, `Crouch`) with shared Past+Future schema, `PoseHistory`, `BlendStack`, and Root Motion Steering.
   - Implemented Traversal / Parkour (`Hurdle`, `Vault`, `Mantle`, `Climb`) with 3D raycast obstacle scanner, `CHT_GASP_Traversal`, and M55 `MotionWarping`.
   - Ported ALS-style Upper-Body Weapon Overlay (Lyra Pistol/Rifle + VFX + Decals + M61 Audio) blending cleanly to `0` during traversal.
   - Optimized `PoseHistory` FK & `ChooserTable` name hashing (`0.561 ms/frame` 16-bone canonical crowd; `3.862 ms/frame` 90-bone UEFN stress).
5. **Wave 5 — Advanced UE5.5 Extensions (`Phase 93.4`, `4/4`)**
   - **`M64-E0.1`:** BlendSpace1D/2D references inside `PoseSearchDatabase`, optional `BSPR` `KTDC POSE` v2 section, and native BlendSpace evaluation inside `BlendStack`.
   - **`M64-E0.2`:** Optional `PoseSearchIndexMode::PCA_PQ` (`PoseSearchPCAPQIndex` — deterministic Jacobi PCA + k-means++ coarse IVF + residual 8-bit ADC PQ + exact top-K rerank + optional `PQPQ` `KTDC` section): `46.97 µs` avg query & `1.000` recall@10 on `100,000` synthetic 32-dim poses (`1.24 MB`).
   - **`M64-E1.1`:** Multi-Character Interaction Motion Matching (`PoseSearchInteractionDatabase`, `RelativeActorPosition`/`RelativeActorHeading`/`InteractionRole` schema channels + optional `IROL` `KTDC PSSC` section, zero-alloc `QuerySynchronized`, paired `MotionWarpTargetComponent` helpers).
   - **`M64-E1.2`:** Compact `12 B` `ReplicatedMotionMatchState` over M63 `SceneReplicationManager` (`MotionMatchReplicationComponent`, zero client searches on simulated proxies, stale-packet rejection, jitter catch-up, `120 B/s` @ 10 Hz, `0 B` overhead when absent/unchanged).

## Checkpoint Commit Ledger (`20/20`)

| Checkpoint | Commit | Summary |
| :--- | :---: | :--- |
| `M64-A0.1` | `0bfdee81` | `PoseSearchSchema` with Past+Future trajectory support |
| `M64-A0.2` | `3d27314d` | Zero-alloc `PoseHistory` `PoseVM` node and query builder |
| `M64-A1.1` | `7e881cf7` | `PoseSearchWindow`, `MirrorDataTable` & `KTDC POSE` v2 |
| `M64-A1.2` | `3f5d5199` | `KiteM64MotionMatchingCoreTests` (Wave 1) |
| `M64-B0.1` | `0c3a0006` | Multi-clip `MotionMatching BlendStack` with inertial overflow fallback |
| `M64-B0.2` | `6fb48bbe` | `InterruptMode` & zero-alloc `PoseSearchCostBreakdown` telemetry |
| `M64-B1.1` | `eec8212b` | `ChooserTable` asset, `KTDC CHSR`, `SelectByChooser` & ABI-v5 helper |
| `M64-B1.2` | `eab2e5b1` | `KiteM64BlendStackAndChooserTests` (Wave 2) |
| `M64-C0.1` | `f6e5d2e6` | Root Motion Steering & `PoseHistory` world transform sync |
| `M64-C0.2` | `171ae0e2` | `ShowMotionMatching` viewport overlay & live `BlendStack` cost panel |
| `M64-C1.1` | `70b053a6` | Editor UI tools for Schema, Chooser, Window & MirrorDataTable |
| `M64-C1.2` | `295d0470` | `AssetLinter` `A015`–`A018`, `mm-inspect`/`chooser-inspect` & Wave 3 tests |
| `M64-D0.1` | `ef34971c` | `GASPAniGym` migration to `CHT_GASP_Locomotion`, split DBs & `BlendStack` |
| `M64-D0.2` | `6e31eaa7` | `GASPAniGym` Traversal parkour chooser, montages & obstacle scanner |
| `M64-D1.1` | `b39d4551` | ALS-style upper-body weapon overlay, VFX, decals & M61 audio |
| `M64-D1.2` | `41a760fa` | `PoseHistory` FK & Chooser hash opts, lint/crowd/CTests & docs |
| `M64-E0.1` | `846e7c08` | `BlendSpace1D`/`2D` inside `PoseSearchDatabase` & `BlendStack` |
| `M64-E0.2` | `0890a871` | PCA + residual `IVF-PQ` search index for `>50K`-pose DBs |
| `M64-E1.1` | `eb6a9051` | Multi-Character Interaction Motion Matching & paired warp helper |
| `M64-E1.2` | *(this commit)* | `12 B` M63 replication, UTF-8 animation I/O fix, closure gates & scorecard |

## Notable Fixes Surfaced During Closure Verification

1. **Windows UTF-8 path safety in Animation I/O:** The `OPT09 đồ animation` external Unicode export fixture exposed narrow-codepage `std::filesystem::path` conversions (`.string()`/`.generic_string()` and unwrapped UTF-8 `std::string` arguments passed to `FileSystem::*`). Fixed across 7 files under `Engine/Animation/src/` and `Engine/Cooker/src/AssetLinter_MotionMatching.cpp` using `PathFromUtf8` / `PathToUtf8`.
2. **`verify_runtime_export.py` `animation` fixture & LZ4 probe:** Added missing required `inverseBind0..3` columns to the synthetic `HeroRig.kiteasset` fixture and aligned `verify_animation_ktdc_archive` with `verify_audio_ktdc_archive`/`verify_weather_ktdc_archive` to probe the uncompressed `KTDC` literal prefix on LZ4-compressed `KTPK` v2 entries.
3. **`TestNetworkedMotionMatchReplication` clip binding:** Passed `resolvedClips` into `CompiledControllerProgram::Compile` so `PoseDbClipToProgramClip` maps clip entries properly during the replication test.

## Honest `NOT RUN` Ledger

- **Interactive Desktop GUI Walkthrough:** Live visual testing of `ChooserTable` spreadsheet editing, `ShowMotionMatching` trajectory overlay, and interactive `GASPAniGym` Play mode inside `KiteEditor` was **`NOT RUN`** (requires an interactive desktop session).
- All local commits remain on `main` and have **not** been pushed.
