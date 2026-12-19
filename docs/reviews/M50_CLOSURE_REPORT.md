# M50 release review

**19 December 2026 · Automated engineering PASS (Gate 09 manual walkthrough NOT RUN) · candidate `99fa4a70`**

All automated engineering checks, integration tests, shader/architecture audits, 6-case Release runtime exports, and the 6-trial 1M-object `1080p High` desktop traversal scorecard passed on frozen commit `99fa4a70`. Gate 09 (manual interactive Desktop Editor walkthrough with human-reviewed capture) remains `NOT RUN` because it cannot be performed headlessly; therefore no final `10/10` sign-off score is claimed here. Optional features (HLOD Tier 1, Bayer dither fade, second-vendor GPU) remain disabled/`NOT RUN`.

The [user guide](../guides/OPEN_WORLD_GUIDE.md) describes the supported Tier 0 workflow. Use a project copy. Keep the previous world package and matching save generation available.

## What ran on `99fa4a70`

| Scope | Result | Record |
|---|---|---|
| Architecture & shader layout | PASS | `check_architecture.py` scanned 1,488 files and 37 CMake files (`KITE_ARCH_CHECK PASS`). `check_m50_cull_layout.py` passed 6/6 DXIL + SPIR-V checks (`t3`/`t25 space8 stride=16 offsets=0,4,8,12`). |
| Full `ALL_BUILD` & 13 integration targets | PASS | Release (`15.23s`) and Debug (`10.17s`) `ALL_BUILD` passed; 13 integration test targets built explicitly (`CMakeLists.txt` uses `add_subdirectory(Tests EXCLUDE_FROM_ALL)`). |
| 15 integration CPU CTests | PASS | Release `15/15` (`15.11s`) and Debug `15/15` (`154.78s`), covering M50 (7 tests), CookerLint, ArchitectureBoundaryChecks, M43 (2), M44, M49, and M54 (2). See [verification-release.json](../milestones/MILESTONE_50_OPEN_WORLD_CULLING_STREAMING_AND_STATIC_HLOD/evidence/wave3/verification-release.json). |
| 7 integration GPU CTests (`-j 1 -V`) | PASS | Release `7/7` (`124.76s`) and Debug `7/7` (`188.28s`), covering M26, M29B, M50 GPU (4 tests), and M54 GPU. **0** unexpected `[NRI Error]`, `Validation Error:`, `VK_ERROR_DEVICE_LOST`, or `[FAIL]` (only the 4 intentional fault-injection breadcrumbs in M29B & M54). `M50-26 cross-API proxy PSNR (Vulkan vs D3D12) = 116.069 dB`. |
| Visibility & cross-API parity (`report_m50_visibility.py`) | PASS | All 6 depth/ID comparisons: `depth-PSNR = inf dB`, `ID-delta = 0`. Cross-API normalized RGB PSNR: `109.08 dB` (`visible`), `108.29 dB` (`reject`). `visible` mode 1 p95 ratio `≤ 1.0017`; `reject` reduction `16.00×` (p95 ratio `0.5745–0.6337`). Executed on identical engine binaries `ea4109f5`. |
| Editor automation (`--verify-world-partition`) | PASS | Release completed in `0.84s` (`WORLD_EDITOR cells=2 cancel=1 cache=1 undo=1 headless_parity=1`). [editor.csv](../milestones/MILESTONE_50_OPEN_WORLD_CULLING_STREAMING_AND_STATIC_HLOD/evidence/wave3/editor.csv) matches prior index hash `d3fcacbfd48e...`. |
| 6-case Release runtime export matrix | PASS | `verify_runtime_export.py` passed `empty`, `vehicle`, `spline`, `terrain`, `project`, and `world_partition` (`852.53s`), including `world_partition-cells-dx12/vulkan`, corrupt atlas/cell rejections, save/restore, and missing-package rejection. |
| 6-trial 1M-object `1080p High` traversal | PASS | [Clean 6/6 run](M50_OPEN_WORLD_SCORECARD.md) on `99fa4a70` (`traversal-release.json`): D3D12 `p95 = 12.48–13.80 ms`, `p99 = 13.81–16.30 ms`, `pump p99 = 1.65–1.89 ms`; Vulkan `p95 = 13.78–14.17 ms`, `p99 = 14.71–15.80 ms`, `pump p99 = 1.74–1.88 ms`; `over_50ms = 0` on all 6 trials; `0` scratch fallbacks; `0` GPU errors. (Note: an initial post-export run missed `vulkan/3` p95 by `0.083 ms` at `16.7531 ms`; documented in scorecard.) |
| Interactive Editor walkthrough (Gate 09) | NOT RUN | Manual human-reviewed capture of the [specified authoring sequence](../milestones/MILESTONE_50_OPEN_WORLD_CULLING_STREAMING_AND_STATIC_HLOD/PLAN.md#editor-walkthrough) cannot be executed headlessly. |
| Unrelated `EXCLUDE_FROM_ALL` suites | NOT RUN | Historical test targets outside the 22-test M50/integration matrix were not rebuilt or run (note: pre-existing `KiteM53CapabilityProbeTests` fails because M53 commit `2cde3076` claimed lint codes `M014–M021`; unrelated to M50). |
| Optional HLOD Tier 1 / Bayer dither / 2nd-vendor GPU | NOT RUN | Disabled / single RTX 3070 available. |

### Key fixes landing between `2c5c2934` and `99fa4a70`

- `d7d7b163`: Respect explicit `MutationMicros` budgets above 2 ms in `WorldStream::Mutate`.
- `dcf3e40a`: Guard bidirectional D3D12 `Graphics <-> AsyncCompute` host-guarded cross-queue handoff (`RHIDeviceSubmit.cpp`) and disable `ContactShadows` in VisBuffer-only `KiteM26ContractAndPolicyTests`, resolving the D3D12 `0x887A0005` device loss seen on `2c5c2934`.
- `bc9c4d1b`: Index-sort draw queues, deduplicate prepare/normal/instance-stream work, add index-independent `SurfaceNormalBatches` snapshot (`856/1138 -> 14/19` draws), and predecode `StaticHLOD` off-thread.
- `ea4109f5`: Split `FroxelFogPass` volume compute from apply so `AsyncCompute` overlaps `VisBuffer`/`SSR` (D3D12 cross-queue host wait `3,323 -> 183 µs/frame`).
- `99fa4a70`: Added opt-out/rotated auxiliary-view parity (`M50-05B`), 5-subsystem receipts/rollback/boundary deadline/plugin closure/revision migration (`M50-GATE04..07`), and cross-API proxy PSNR (`M50-26 = 116.069 dB`).

## Canonical requirements

| Requirement | Result | Evidence or note |
|---|---|---|
| C50-01 · Metadata and codecs | PASS | A and C covered legacy defaults, world settings, validation, and document round trips. |
| C50-02 · Grid parity and scratch | PASS | `M50-03`, `M50-05B` (opt-out + rotated aux views), 100K layouts, and `0` scratch fallbacks in all 6 1M trials. |
| C50-03 · Conservative thresholds | PASS | `M50-04`, `M50-05`, LWC, off-axis `1.68355 px`, WPO/spline/M51 displacement. |
| C50-04 · GPU instance stream | PASS | Full/delta uploads, indirect culling, capacity, and `check_m50_cull_layout.py` 6/6 DXIL+SPIR-V. |
| C50-05 · Selection and recovery | PASS | Suite B (`depth-PSNR = inf`, `ID-delta = 0`), `M50-05B` shadow/probe/aux view parity, and `16.00×` reject reduction. |
| C50-06 · Counters and transitions | PASS | Delayed per-view/generation counters, atomic fallback, and live proxy/detail handoffs in suite D and `world_partition` player. |
| C50-07 · Bounded activation | PASS | Child-first hierarchy publication and all 6 Release trials meet `pump p99 ≤ 2.0 ms` (`1.65–1.89 ms`). |
| C50-08 · Live systems and persistence | PASS | `M50-GATE04..07` 5-subsystem receipts, rollback on script failure, boundary deadline, and save/restore/migration. |
| C50-09 · Ownership and packaging | PASS | Deterministic cook, signed cells, mandatory plugin provider rejection/pass, and 6-case Strict VFS export matrix. |
| C50-10 · Static HLOD | PASS | Tier 0 `SHLD`, BC7/BC5 atlases, invalidation, `M50-26` cross-API PSNR `116.069 dB`. (Optional Tier 1 disabled/`NOT RUN`.) |
| C50-11 · Coverage and editing | PARTIAL | Automated `KiteEditor --verify-world-partition` passed; Gate 09 manual interactive Desktop Editor walkthrough is `NOT RUN`. |
| C50-12 · Integrated release | PASS (automated) | All 6 clean Release traversal trials, 15/15 CPU, 7/7 GPU, and 6-case export passed on `99fa4a70` with `0` unexpected GPU errors. |

## Release gates

| Gate | Result | Notes |
|---|---|---|
| 01 · Compatibility | PASS | Legacy opt-out parity (`M50-05B`), `visible` mode 1 p95 ratio `0.9966–1.0017` (`≤ 1.05`), M43/M44/M49/M54 regressions pass. |
| 02 · Visibility | PASS | `M50-03..05`, `M50-05B` rotated ortho/perspective shadow/probe/aux views vs reference scan, 100K layouts. |
| 03 · GPU geometry | PASS | `report_m50_visibility.py --benchmark --frames`: `depth-PSNR = inf dB`, `ID-delta = 0`, RGB PSNR `109.08`/`108.29 dB`, `16.00×` reject reduction, `check_m50_cull_layout.py` 6/6. |
| 04 · Streaming | PASS | Clean 6-trial `pump p99 = 1.65–1.89 ms` (`≤ 2.0 ms`), `peak_reserved = 59.05 MB`, `drained_bytes = 0`, `remaining_entities = 0`, boundary crossing deadline (`M50-GATE04..07`). |
| 05 · Simulation | PASS | 5-subsystem receipts (physics, nav, audio, script, plugin), multi-source eviction, script failure rollback, clean unload (`M50-GATE04..07`). |
| 06 · Persistence | PASS | Save/restore in fresh process (`world_partition-save`/`restore`), transfer/tombstone/reset, revision mismatch refusal (`M50-GATE04..07`). |
| 07 · Cooking and export | PASS | `KiteCookerLintTests` (Release + Debug), mandatory plugin check, full 6-case `verify_runtime_export.py` matrix PASS (`852.53s`). |
| 08 · Visual continuity | PASS | `M50-26` IoU `1.0`, MAE `0.001367`, cross-API proxy PSNR `116.069 dB`, forward/reverse handoffs under delayed readiness. |
| 09 · Authoring | NOT RUN (manual) | Automated `KiteEditor --verify-world-partition` PASS (`0.84s`); manual interactive Desktop Editor walkthrough with human-reviewed capture remains `NOT RUN`. |
| 10 · Performance and reliability | PASS | Clean 6/6 traversal (`D3D12 p95 = 12.48–13.80 ms`, `Vulkan p95 = 13.78–14.17 ms`, `over_50ms = 0`), `0` unexpected GPU errors across Debug & Release, `KITE_ARCH_CHECK PASS`. |

## Evidence

- [Release verification manifest (`99fa4a70`)](../milestones/MILESTONE_50_OPEN_WORLD_CULLING_STREAMING_AND_STATIC_HLOD/evidence/wave3/verification-release.json)
- [Clean 6-trial scorecard summary (`99fa4a70`)](../milestones/MILESTONE_50_OPEN_WORLD_CULLING_STREAMING_AND_STATIC_HLOD/evidence/wave3/traversal-release.json)
- [Editor verification trace (`99fa4a70`)](../milestones/MILESTONE_50_OPEN_WORLD_CULLING_STREAMING_AND_STATIC_HLOD/evidence/wave3/editor.csv)
- Historical baseline records on `2c5c2934` and `c6523b29` remain archived in `evidence/wave3/traversal-local.*`, `evidence/wave3/traversal.*`, and `evidence/wave3/integration.json`.
