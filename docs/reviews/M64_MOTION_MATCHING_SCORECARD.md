# Milestone 64 — Motion Matching 2.0, Chooser Tables & Traversal Scorecard

- **Status:** Completed & Verified (`20/20` checkpoints — Waves 1–5; interactive `KiteEditor` GUI walkthrough `NOT RUN`)
- **Date:** 2026-12-25
- **Branch:** `main` (local commits, not pushed)
- **Plan / Architecture:** [`PLAN.md`](../milestones/MILESTONE_64_MOTION_MATCHING_2_0/PLAN.md) · [`ARCHITECTURE.md`](../milestones/MILESTONE_64_MOTION_MATCHING_2_0/ARCHITECTURE.md)
- **Closure Report:** [`M64_CLOSURE_REPORT.md`](M64_CLOSURE_REPORT.md)

## Verification Summary (Directly Observed)

| Gate | Configuration / Command | Result | Observed Evidence |
| :--- | :--- | :---: | :--- |
| Release CPU CTest suite (`M64`, `M63`, `M59`, `M55`, `M38`) | `ctest --test-dir build -C Release -L cpu -R "^KiteM64\|^KiteM63(Replication\|Prediction)\|^KiteM59\|^KiteM55\|^KiteM38" -j 8 --output-on-failure` | **PASS** | `17/17` passed (`16/17` in initial batch + `KiteM64Wave5AdvancedTests` isolated `0.23s` after passing `resolvedClips` to `Compile`; post-UTF-8 fix re-verified `3/3` `KiteM64Wave5AdvancedTests` `0.29s`, `KiteM64SteeringAndToolingTests` `0.37s`, `KiteM64GASPShowcaseTests` `18.51s`) |
| Release GPU Animation CTest suite | `ctest --test-dir build -C Release -L gpu -R "KiteM29CCompressionAndVertex48BTests\|KiteM38MorphTargetsTests_GPU\|KiteM38DQSAndLocomotionWarpingTests_GPU" -j 1 --output-on-failure` | **PASS** | `3/3` passed (`16.88s` real: `KiteM29CCompressionAndVertex48BTests` `4.03s`, `KiteM38MorphTargetsTests_GPU` `6.94s`, `KiteM38DQSAndLocomotionWarpingTests_GPU` `5.85s`) |
| 12s `GASPAniGym` Smoothness Probe | `KiteM64GASPShowcaseTests` (`M64-D0.1`) | **PASS** | `5/5` split DBs, `poseHistorySamples=64`, `maxLayers=4`, `maxPelvisDelta=0.1413m`, `steadySpikes=0`, `nanCount=0` |
| `500`-Actor Crowd Benchmark (Release) | `build/Tests/Release/KiteM64GASPShowcaseTests.exe --benchmark` | **PASS** | M64 Canonical 16-bone: `total=33.65 ms`, **`avg=0.561 ms/frame`** (`<= 2.5 ms/frame` target); GASP 90-bone UEFN stress: `total=231.69 ms`, `avg=3.862 ms/frame` |
| `100K`-Pose `PCA_PQ` Benchmark (Wave 5) | `build/Tests/Release/KiteM64Wave5AdvancedTests.exe --benchmark` | **PASS** | `N=100000`, `dim=32->15` (`var=0.978`), `build=786.7ms`, **`query=46.97us`** (`<= 80 us` target), **`recall@10=1.000`**, `maxRatio=1.000`, `bytes=1236864` (`~1.24 MB`) |
| Wave 5 BlendSpace-in-PSDB (`M64-E0.1`) | `KiteM64Wave5AdvancedTests` | **PASS** | `entries=140`, `bsIndex=1`, `param=(3.50, 0.00)`, `cost=23.843`, `BSPR` KTDC round-trip & native `BlendStack` eval verified |
| Wave 5 Interaction MM (`M64-E1.1`) | `KiteM64Wave5AdvancedTests` | **PASS** | `samples=60`, `front=(Takedown_Front_A, t=0.20, cost=0.375)`, `rear=(Takedown_Rear_A, t=0.50, cost=0.960)`, paired `MotionWarpTargetComponent` verified |
| Wave 5 12B M63 Replication (`M64-E1.2`) | `KiteM64Wave5AdvancedTests` | **PASS** | `sizeof=12B`, `rate10Hz=120B/s`, `fullPkt=84B` vs `noMMPkt=72B` (`+12B` exact trailer, `0B` when absent/unchanged), **`clientSearches=0`**, stale-packet rejection & 40ms jitter catch-up verified |
| `GASPAniGym` Project Lint | `build/Tools/KiteCooker/Release/KiteCooker.exe lint --project Samples\GASPAniGym\GASPAniGym.kiteproj` | **PASS** | `0 errors, 0 warnings` (`134` reachable, `3` editor-only excluded) (`2.38s`) |
| Static Shipping Export (`animation`, Unicode path) | `python scripts/verify_runtime_export.py build/Editor/Release/KiteEditor.exe --output build/Verification/m64_animation_export --configuration Release --cases animation` | **PASS** | `60.78s`; `animation-export 0`, `animation-packaged-preflight 0`, `animation-imports 0`, `animation-dx12 0`, `animation-vulkan 0`, `animation-missing-package 1`; `animation-ktdc.json`: `MNTG` (`AttackMontage.kiteasset`), `RIGG` (`HeroRigGraph.kiteasset`) under `OPT09 đồ animation` |
| Architecture Boundary Check | `python scripts/check_architecture.py` | **PASS** | `Files scanned: 1657; CMake files: 41; KITE_ARCH_CHECK PASS` (`8.91s`) |
| Editor UI Color Audit | `python scripts/audit_editor_ui_colors.py` | **PASS** | `0 unexplained literals` (`13` allowlisted domain/gizmo files, `170` documented hits) (`0.19s`) |
| Interactive Desktop GUI Walkthrough | Live `ChooserTable`, Trajectory Overlay & `GASPAniGym` Play test in `KiteEditor` | **`NOT RUN`** | Requires interactive desktop session |

## New M64 Animation Translation Unit Line-Count Audit (`<= 1,000` Lines Target)

| File | Lines | Status |
| :--- | ---: | :---: |
| `Engine/Animation/src/PoseSearchPCAPQ.cpp` | 711 | PASS |
| `Engine/Animation/src/ChooserTable.cpp` | 463 | PASS |
| `Engine/Animation/src/PoseSearchSchema.cpp` | 439 | PASS |
| `Engine/Animation/src/PoseHistory.cpp` | 397 | PASS |
| `Engine/Animation/src/PoseSearchBlendSpace.cpp` | 386 | PASS |
| `Engine/Animation/src/MirrorDataTable.cpp` | 278 | PASS |
| `Engine/Animation/src/PoseSearchInteraction.cpp` | 232 | PASS |
| `Engine/Animation/src/ChooserAssetCodec.cpp` | 216 | PASS |
| `Engine/Animation/src/MotionMatchBlendStack.cpp` | 203 | PASS |
| `Engine/Animation/src/MotionMatchReplication.cpp` | 80 | PASS |

All **10/10** audited new M64 `.cpp` translation units under `Engine/Animation/src/` are well under the `1,000`-line limit (`MAX=711`).
