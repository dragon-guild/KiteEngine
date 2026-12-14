# Milestone 54 Performance Hardening Scorecard

**Milestone:** M54 · Render & Material Performance Hardening, Bindless Unification & Terrain RVT (Phase 83)  
**Hardware / OS Baseline:** NVIDIA GeForce RTX 3070 (`8232 MB` VRAM), Intel Core i5-13400 (`16` logical processors), Windows 11 Pro (`10.0.26300`), driver `32.0.16.1088`  
**Evidence Files:** [`wave0_baseline.json`](../milestones/MILESTONE_54_RENDER_AND_MATERIAL_PERFORMANCE_HARDENING/evidence/wave0_baseline.json) · [`wave1_m50_results.json`](../milestones/MILESTONE_54_RENDER_AND_MATERIAL_PERFORMANCE_HARDENING/evidence/wave1_m50_results.json) · [`wave2_bindless_terrain_results.json`](../milestones/MILESTONE_54_RENDER_AND_MATERIAL_PERFORMANCE_HARDENING/evidence/wave2_bindless_terrain_results.json) · [`wave3_command_record_eval.json`](../milestones/MILESTONE_54_RENDER_AND_MATERIAL_PERFORMANCE_HARDENING/evidence/wave3_command_record_eval.json) · [`wave3_policy_and_aliasing_results.json`](../milestones/MILESTONE_54_RENDER_AND_MATERIAL_PERFORMANCE_HARDENING/evidence/wave3_policy_and_aliasing_results.json) · [`wave4_terrain_rvt_results.json`](../milestones/MILESTONE_54_RENDER_AND_MATERIAL_PERFORMANCE_HARDENING/evidence/wave4_terrain_rvt_results.json) · [`wave5_m50_post_m54_results.json`](../milestones/MILESTONE_54_RENDER_AND_MATERIAL_PERFORMANCE_HARDENING/evidence/wave5_m50_post_m54_results.json)

---

## 1. Open-World 1M-Object `1080p` High Traversal (`KiteM50OpenWorldScaleScorecardTests`)

Command: `KiteM50OpenWorldScaleScorecardTests.exe --gpu --no-validation --profile desktop-1080p --objects 1000000 --grid 16 --backend <vulkan|d3d12> --warmup 120 --frames 1000 --trial <1|2> --output <dir>`

| Metric | Target | Wave 0 D3D12 Median | Wave 1 D3D12 (`e6f5abc5`) | Post-M54 P23 D3D12 Trial 1 | Wave 0 Vulkan Median | Wave 1 Vulkan (`e6f5abc5`) | Post-M54 P23 Vulkan Trial 1 | Post-M54 P23 Vulkan Trial 2 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| `present p50` (ms) | — | 21.25 | 14.5641 | 15.7937 | 20.85 | 10.2678 | 14.8292 | 14.2592 |
| `present p95` (ms) | `<= 16.67` | 29.11 | 17.8389 (`FAIL`) | 19.9401 (`FAIL`) | 31.41 | **13.2815 (`PASS`)** | 20.3353 (`FAIL`) | 17.7802 (`FAIL`) |
| `present p99` (ms) | `<= 25.0` | 31.87 | **20.7124 (`PASS`)** | **22.1047 (`PASS`)** | 33.86 | **13.9458 (`PASS`)** | **23.8275 (`PASS`)** | **19.4824 (`PASS`)** |
| `present max` (ms) | — | 50.21 | 39.7946 | 39.6494 | 39.51 | 20.2601 | 44.9563 | 33.7357 |
| `owner p95` (ms) | — | — | 17.471 | 19.5413 | — | 12.932 | 16.7513 | 14.3151 |
| `extract p95` (ms) | — | 9.13–11.91 (revisit spike 30.26–30.57) | 3.440 | 4.5306 | 9.13–11.91 (revisit spike 30.26–30.57) | 3.260 | 3.7058 | 3.4247 |
| `pump p99` (ms) | `<= 2.0` | 2.56 | **1.9399 (`PASS`)** | **1.7657 (`PASS`)** | 2.69 | **1.9343 (`PASS`)** | 2.1422 (`FAIL`) | **1.8653 (`PASS`)** |
| `gpu p95` (ms) | — | 10.62 | 6.68262 | 6.66829 | 10.24 | 4.98749 | 5.97187 | 5.71613 |
| Frames `> 50 ms` | `0` | 1 | **0 (`PASS`)** | **0 (`PASS`)** | **0 (`PASS`)** | **0 (`PASS`)** | **0 (`PASS`)** | **0 (`PASS`)** |

**Honest Assessment:**
- Relative to Wave 0 (`29.11 ms` D3D12 / `31.41 ms` Vulkan), M54 reduced `present p95` by `31.5%` on D3D12 (`19.94 ms`) and `43.4%` on Vulkan Trial 2 (`17.78 ms`, with `owner p95 = 14.32 ms`), eliminated revisit extraction spikes (`30.26–30.57 ms` down to `extract p95 = 3.42–4.53 ms`), and satisfied `present p99 <= 25.0 ms`, `over_50ms == 0`, and `pump p99 <= 2.0 ms` (D3D12 `1.7657 ms`, Vulkan Trial 2 `1.8653 ms`; Vulkan Trial 1 had one `12.75 ms` pump outlier raising `pump p99` to `2.1422 ms`).
- **Remaining gap:** `present p95 <= 16.67 ms` passed in Wave 1 on Vulkan (`13.28 ms`), while post-M54 P23 release trials measured `17.78 ms` on Vulkan Trial 2 (`owner p95 = 14.32 ms`, `presenter.RenderFrame` delta `~3.46 ms`) and `19.94 ms` on D3D12 (`17.84 ms` in Wave 1). Therefore the Open-World `present p95 <= 16.67 ms` gate stays open (`PARTIAL`, not claimed as passed at M54 closure).

---

## 2. Sandbox Scene & Bindless Unification / Instanced Terrain (`Wave 0` vs `Wave 2`)

Baseline (`wave0_baseline.json`) vs post-Wave 2 (`wave2_bindless_terrain_results.json`, `Test.kitescene` `1103x579` D3D12 60-frame steady state):

| Metric | Wave 0 NoTerrain | Wave 0 Flat 2-Layer Terrain | Wave 0 Sculpted 2-Layer Terrain | Wave 2 (`P14`) Terrain (`d3dc6f60`) |
|---|---:|---:|---:|---:|
| Frame avg (ms) / FPS | 3.769 / 265.4 | 4.954 / 201.9 | 5.429 / 184.2 | — (sub-stage profile below) |
| `Scene::DrawList::PrepareQueue` (ms) | — | 0.3604 | 0.4183 | **0.1326** (`-68.3%` vs sculpted, `<= 0.55 ms` PASS) |
| `RHI::DescriptorUpdate` (ms) / calls | 0.186 / 256 | 0.4021 / 271.6 | 0.4613 / 271.2 | **0.0265 / 53.25** (`-94.3%` ms vs sculpted) |
| `OpaqueAndSky` GPU (ms) | — | 0.696 | 1.172 | **0.3646** (`-68.9%` vs sculpted) |
| `SurfaceNormals` CPU (ms) / GPU (ms) | — | — | — | **0.0471 / 0.0900** |
| `space0_updates` (`1` vs `16` chunks) | — | — | — | **1** (`+0` per added chunk, PASS) |
| Instanced Terrain (`KiteM54BindlessMaterialAndTerrainTests`) | — | — | — | `BatchedCalls=1`, `CollapsedDraws=15` (`16` chunks -> `1` draw), D3D12/Vulkan parity `Terrain16=93.2853 dB`, `PathAInstanced=120 dB` (P22 run) |

---

## 3. Terrain RVT (`2560x1440`, 8-Layer Direct Splat vs RVT, `Wave 4`)

Source: [`wave4_terrain_rvt_results.json`](../milestones/MILESTONE_54_RENDER_AND_MATERIAL_PERFORMANCE_HARDENING/evidence/wave4_terrain_rvt_results.json) (`--no-validation`, `gtao_enabled: false`) and `KiteM54TerrainRVTTests_GPU` (post-P23 run with validation ON).

| Metric | Target | D3D12 (`wave4`) | Vulkan (`wave4`) | Status |
|---|---:|---:|---:|---|
| 8-layer `1440p` Direct vs RVT PSNR (dB) | `>= 40.0` | **46.6631** | **46.6631** | PASS |
| Teleport frame-0 PSNR (dB) | `>= 40.0` | **48.8743** | **48.8743** | PASS |
| Sculpt invalidation refresh PSNR (dB) | `>= 40.0` | **44.9992** | **44.9991** | PASS |
| Sculpt delta vs pre-sculpt PSNR (dB) | measurable change | **13.9139** | **13.9139** | PASS |
| Orbit VRAM delta (bytes) | `0` | **0** | **0** | PASS |
| Teleport bake GPU (ms) | `<= 1.5` | **0.031744** | **0.024224** | PASS |
| Steady RVT `OpaqueAndSky` GPU (ms) | `<= 1.0` | **0.826581** (`-42.0%` vs `1.42438` direct) | **0.851095** (`-56.2%` vs `1.94158` direct) | PASS |
| Instanced draw batching | `1` draw | `batched_draws=1`, `collapsed_draws=4` (16-chunk `54.68 dB` `collapsed=15` in CTest) | `batched_draws=1`, `collapsed_draws=4` | PASS |

---

## 4. Transient VRAM Aliasing, `CommandRecordMs` & Recovery (`Wave 3`)

Sources: [`wave3_command_record_eval.json`](../milestones/MILESTONE_54_RENDER_AND_MATERIAL_PERFORMANCE_HARDENING/evidence/wave3_command_record_eval.json), [`wave3_policy_and_aliasing_results.json`](../milestones/MILESTONE_54_RENDER_AND_MATERIAL_PERFORMANCE_HARDENING/evidence/wave3_policy_and_aliasing_results.json).

| Metric | Target | D3D12 | Vulkan | Status |
|---|---|---|---|---|
| `1080p` transient VRAM savings | `>= 30%` | **40.1478%** (`133,038,080 -> 79,626,240 B`, `72.5195 dB`) | **40.5668%** (`73.1560 dB`) | PASS |
| `1440p` transient VRAM savings | `>= 30%` | **39.3599%** (`233,439,232 -> 141,557,760 B`, `73.8644 dB`) | **39.4242%** (`74.2169 dB`) | PASS |
| `1,000`-frame RenderWorker + aliasing soak | `0 B` delta | `0 B` delta | `0 B` delta | PASS |
| `DEVICE_LOST` Epoch recovery (`ScopedRHIFault`) | Clean recovery | Epoch `3 -> 4`, `0` `[NRI Error]` | Epoch `7 -> 8`, `0` `[NRI Error]` | PASS |
| `KiteM30OpenWorldTests` `1080p` `CommandRecordMs` | Archive eval | `p50=1.885 ms`, `p95=2.14643 ms` (`combinedDrawPasses=0.25 ms`, `FroxelFogPass=0.75 ms` AsyncCompute) | `p50=0.84 ms`, `p95=1.08 ms` (`combinedDrawPasses=0.20 ms`) | Decision: `retire_parallel_recording` |

---

## 5. Compatibility, Shipping Export & `NOT RUN` Ledger

| Check | Outcome |
|---|---|
| `python scripts/check_architecture.py --root .` | `KITE_ARCH_CHECK PASS` (`1397` files, `37` CMake files, `0` violations) |
| `verify_runtime_export.py` (`Release`, 6 cases, 48 subchecks) | `PASS` (`0` mismatches across `world_partition`, `empty`, `vehicle`, `spline`, `terrain`, `project`; `841` `.kiteshader` artifacts prewarmed per case for `dx12,vulkan`; `0` shader cache misses; `0` `[NRI Error]`) |
| Targeted CTest after P23 fix (`KiteM50OpenWorldScaleScorecardTests(_GPU_D3D12|_Vulkan)?`, `KiteM54ExtractionAndStreamingTests`, `KiteM54TerrainRVTTests(_GPU)?`) | `6/6 PASS`, `0` `[NRI Error]` |
| Legacy scene preservation (`Samples/Sandbox/Content/Scenes/Test.kitescene`) | Untouched (`git diff` empty) |
| Interactive Desktop Editor GUI walkthrough | **NOT RUN** (headless CLI/CTest/GPU runtime verification only) |
| Non-NVIDIA GPU vendors (AMD Radeon / Intel discrete & Arc) | **NOT RUN** (verified on NVIDIA GeForce RTX 3070 D3D12 & Vulkan only) |
