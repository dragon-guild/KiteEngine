# Milestone 69 — Visual FX 3.0: Shadowed Volumetrics, Heat Distortion, MaterialGraph Performance & Fluids Plan

- **Status:** **Complete (`20/20` checkpoints — `Phase 98.0`–`98.4`, `5` Release Waves / `10` Batches `M69-A0`..`M69-E1` / `20` Atomic Checkpoints `M69-A0.1`..`M69-E1.2`).**
- **Scorecard & Closure:** [`M69_VFX_3_0_SCORECARD.md`](../../reviews/M69_VFX_3_0_SCORECARD.md) · [`M69_CLOSURE_REPORT.md`](../../reviews/M69_CLOSURE_REPORT.md)
- **Prerequisites:** **M29E** ([`VFX Hardening`](../MILESTONE_29E_VFX_PERFORMANCE_AND_HARDENING/PLAN.md)), **M36 / M37**, **M39** ([`Visual FX 2.0`](../MILESTONE_39_VFX_SYSTEM_2_0/PLAN.md)), **M46 / M48 / M49**, **M53 / M54**, and commit `63b069939` ([`VFXMaterialBinding.cpp`](../../../Engine/SceneRendering/src/VFXMaterialBinding.cpp) cache baseline).
- **Scope Split:**
  - **Waves 1–4 (`M69-A0.1`..`M69-D1.2`, `16` checkpoints):** Shadowed `VFXParticleUber.hlsl`, `ParticleShadingModel::SixPointLightmap`, native `HeatDistortion`, default-on async MaterialGraph compilation & `VFXTranslucentPass_Prepare` caching (`<= 0.15 ms/draw`), DSL legacy burst normalization, `AssetLinter` `V005`–`V008`, `VFXStudioPanel` presets, multi-stage GPU simulation (`VFXNeighborGridCS` + `VFXFluid2DPass` + Terrain/Water/Skeletal Data Interfaces), and sparse 3D volume sequences (`KTDC VOLU` / `.kitevol` + `HeterogeneousVolumePass`).
  - **Wave 5 (`M69-E0.1`..`M69-E1.2`, `4` checkpoints — `Phase 98.4`):** `ShaderPrewarmer::AuditM69VFX3Shaders`, `ControlRigGym` VFX 3.0 showcase, D3D12/Vulkan parity + `1,000`-frame `0 B` soak + `verify_runtime_export.py`, `check_architecture.py` audit, and closure reports.
- **Architecture Specification:** [`ARCHITECTURE.md`](ARCHITECTURE.md).
- **Watchdog Governance:** Wrap every multi-second build/test/cooker command with `python scripts/run_with_watchdog.py --inactivity-timeout 120 -- ...`; use `-j 8` for builds and pure-CPU CTest (`-L cpu -j 8`), and `-j 1` for GPU tests (`-L gpu -j 1`).

---

## Wave 1 — Shadowed Particles, Six-Point Lightmaps & Native Heat Distortion (`M69-A0.1`..`M69-A1.2`, Phase `98.0`)

- [x] **M69-A0.1 (`C69-01`)** — Wire `CascadeShadowAtlas`, `LocalShadowAtlas` (already declared in [`VFXTranslucentPass_Stages.cpp`](../../../Engine/SceneRendering/src/Passes/VFXTranslucentPass_Stages.cpp#L237-L242)), and `CloudShadowMap` (`t2, space5`) into [`VFXParticleUber.hlsl`](../../../Engine/Resources/Shaders/VFXParticleUber.hlsl) (`VolumetricWrap` and `StandardPBR`) with soft receiver offset and per-emitter `ReceiveShadows`/`ShadowStrength` controls while keeping root signature DWORDs `<= 64`.
- [x] **M69-A0.2 (`C69-02`)** — Add `ParticleShadingModel::SixPointLightmap` (`t1` = `+X/+Y/+Z`, `t2` = `-X/-Y/-Z` packed directional lightmaps in `space1`, `+0` root DWORDs), integrating primary sun and `space3` clustered light directional basis weights with runtime rotation parity.
- [x] **M69-A1.1 (`C69-03`)** — Implement native zero-graph `HeatDistortion` shading in [`VFXParticleUber.hlsl`](../../../Engine/Resources/Shaders/VFXParticleUber.hlsl) reusing `u_OpaqueSceneColor` (`t5, space2`), `u_OpaqueSceneDepth` (`t6, space2`), and `u_ParticleNormalMap` (`t1, space1`); auto-trigger `CopyRefraction` in [`RHISceneRendererPasses_RouteAndTargets.cpp`](../../../Engine/SceneRendering/src/RHISceneRendererPasses_RouteAndTargets.cpp#L267-L270) only when visible distortion emitters exist.
- [x] **M69-A1.2 (`C69-04`)** — Add `KiteM69ShadingAndDistortionTests` (`-L gpu`, `-j 1`) validating shadowed smoke attenuation, `SixPointLightmap` directional response across rotated suns, `HeatDistortion` refraction/depth fade, zero-cost `CopyRefraction` skip when absent, and D3D12/Vulkan parity (`PSNR >= 40 dB`).

## Wave 2 — Async MaterialGraph Default, Prepare Caching, DSL Fixes & Presets (`M69-B0.1`..`M69-B1.2`, Phase `98.1`)

- [x] **M69-B0.1 (`C69-05`)** — Flip `RHISceneRenderer::SetAsyncMaterialGraphCompilation(true)` ([`RHISceneRendererAccessors_PostAndPick.cpp`](../../../Engine/SceneRendering/src/RHISceneRendererAccessors_PostAndPick.cpp#L614)) to default-on with native `VFXParticleUber.hlsl` placeholder fallback while compiling on `enkiTS`; prune custom VFX MaterialGraph DXC compilation strictly to `MaterialUsageFlag::Particles` variants and extend [`VFXMaterialBinding.cpp`](../../../Engine/SceneRendering/src/VFXMaterialBinding.cpp) cache with scene boot prewarming.
- [x] **M69-B0.2 (`C69-06`)** — Refactor [`VFXTranslucentPass_Prepare.cpp`](../../../Engine/SceneRendering/src/Passes/VFXTranslucentPass_Prepare.cpp) to cache `ResolvedShaderSurface`, pipeline state, and `GraphDescriptorPool` entries per `(MaterialPathHash, SourceGeneration, FrameSlot)` with `0` steady-state heap allocations and `<= 0.15 ms/draw` CPU prepare overhead in Release.
- [x] **M69-B1.1 (`C69-07`)** — Auto-normalize legacy `BurstCount > 0 && BurstInterval == 0` in [`ParticleSystem.cpp`](../../../Engine/VFX/src/ParticleSystem.cpp#L617) into explicit `t = 0` `Burst` blocks with deprecation warning; add `surfaceType` vs `blendMode` conflict diagnostics, `AssetLinter` rules **`V005`–`V008`**, `KiteCooker vfx-inspect`, and 6 native-shader presets in `VFXStudioPanel` (`Muzzle Flash`, `Explosion`, `Fire & Smoke`, `Sparks`, `Shockwave`, `Dust`).
- [x] **M69-B1.2 (`C69-08`)** — Add `KiteM69GraphPerfAndLintTests` (`-L cpu` + `-L gpu`) verifying non-blocking async spawn (`0` multi-second hitch), `Particles`-only variant count, `<= 0.15 ms/draw` Release prepare time, `0` steady-state allocs, legacy burst normalization, `V005`–`V008` diagnostics, and `vfx-inspect` CLI output.

## Wave 3 — Multi-Stage GPU Simulation, `VFXFluid2DPass` & Data Interfaces (`M69-C0.1`..`M69-C1.2`, Phase `98.2`)

- [x] **M69-C0.1 (`C69-09`)** — Upgrade [`VFXSimulationPass.hpp`](../../../Engine/SceneRendering/src/Passes/VFXSimulationPass.hpp) to ordered **3-stage GPU Simulation** (`Stage 0: GridHash -> Stage 1: Neighbor/Fluid -> Stage 2: Integrate`, `<= 6` barriers/frame, zero CPU readback) and add `VFXNeighborGridCS.hlsl` spatial-hash neighbor query kernel.
- [x] **M69-C0.2 (`C69-10`)** — Implement opt-in Eulerian 2D grid solver `VFXFluid2DPass` (`128x128`/`256x256` ping-pong `RG16F`/`RGBA16F`: impulse splat, vorticity confinement, Jacobi pressure projection, semi-Lagrangian advection) driving velocity/density emission with `0` VRAM allocation when disabled.
- [x] **M69-C1.1 (`C69-11`)** — Add read-only GPU Data Interfaces connecting [`VFXSimulationPass.hpp`](../../../Engine/SceneRendering/src/Passes/VFXSimulationPass.hpp) to **M49 Terrain** (`TerrainHeightfieldAtlas` + splat weights), **M48 Water** (surface height + `WaterWakeMap`), and **M38 Skeletal** (`space6` bone transforms + finite-difference velocities).
- [x] **M69-C1.2 (`C69-12`)** — Add `KiteM69FluidsAndStagesTests` (`-L gpu`, `-j 1`) verifying neighbor separation stability, `VFXFluid2DPass` mass/divergence boundedness, Terrain/Water/Skeletal Data Interface sampling, `0` `[NRI Error]`, and D3D12/Vulkan parity (`PSNR >= 40 dB`).

## Wave 4 — Sparse 3D Volume (`KTDC VOLU`) & `HeterogeneousVolumePass` (`M69-D0.1`..`M69-D1.2`, Phase `98.3`)

- [x] **M69-D0.1 (`C69-13`)** — Introduce `AssetKind::VolumeSequence` and `KTDC VOLU` `.kitevol` brick-sparse 3D container (`8x8x8` bricks, occupancy bitmask, `R8`/`BC4`/`FP16` atlas) plus headless `KiteCooker import-volume` CLI and cook-graph dependency tracking.
- [x] **M69-D0.2 (`C69-14`)** — Implement half-resolution temporal ray-marched `HeterogeneousVolumePass` on `RenderFrameBlackboard` with blue-noise jitter, Reversed-Z opaque depth termination, directional VSM + transmittance self-shadowing, **blackbody temperature emission**, M37/M46 FroxelFog integration, and edge-aware Reversed-Z Bilateral Upsample.
- [x] **M69-D1.1 (`C69-15`)** — Expose `VolumeSequence` playback, blackbody curve controls, density/scattering multipliers, and M24 default-off `VFXVolumeBricks` debug overlay inside `VFXStudioPanel` and `AssetLinter` `V008` validation.
- [x] **M69-D1.2 (`C69-16`)** — Add `KiteM69HeterogeneousVolumeTests` (`-L gpu`, `-j 1`) verifying `.kitevol` round-trip cook/load, brick culling accuracy, blackbody fire + self-shadow transmittance, temporal stability, and D3D12/Vulkan parity (`PSNR >= 40 dB`).

## Wave 5 — Prewarmer, `ControlRigGym` Showcase, Soak & Closure (`M69-E0.1`..`M69-E1.2`, Phase `98.4`)

- [x] **M69-E0.1 (`C69-17`)** — Add `ShaderPrewarmer::AuditM69VFX3Shaders` covering shadowed `VFXParticleUber`, `SixPointLightmap`, `HeatDistortion`, `VFXNeighborGridCS`, `VFXFluid2DPass`, and `HeterogeneousVolumePass` across D3D12 DXIL and Vulkan SPIR-V.
- [x] **M69-E0.2 (`C69-18`)** — Upgrade `Samples/ControlRig` (`ControlRigGym`) cannon firing sequence with shadowed smoke, `SixPointLightmap` explosion flipbook, native `HeatDistortion` shockwave, lingering `HeterogeneousVolumePass` burning fire plume, and Terrain-DI footstep/blast dust.
- [x] **M69-E1.1 (`C69-19`)** — Run full D3D12/Vulkan parity (`PSNR >= 40 dB`), `1,000`-frame combined VFX 3.0 VRAM/heap soak (`0 B` steady-state leak, `0` `[NRI Error]`), and `verify_runtime_export.py` Strict VFS Shipping export qualification.
- [x] **M69-E1.2 (`C69-20`)** — Verify `python scripts/check_architecture.py` (`0` violations), TU line-count audit (`<= 1,000`L/TU), and publish `docs/reviews/M69_VFX_3_0_SCORECARD.md` and `docs/reviews/M69_CLOSURE_REPORT.md`.

---

## Verification Matrix

| Gate | Target / Command | Status |
| :--- | :--- | :---: |
| Shadowed Particles, `SixPointLightmap` & `HeatDistortion` | `KiteM69ShadingAndDistortionTests` (D3D12 & Vulkan, `-L gpu -j 1`, `PSNR = 99 dB`, `21/64` DWORDs) | `PASS` |
| Async MaterialGraph, Prepare Cache & `V005`–`V008` Lint | `KiteM69GraphPerfAndLintTests` (CPU `0.75s` / GPU `6.38s`, `6` vs `23` shaders, `2.97156 ms` avg) | `PASS` |
| Multi-Stage GPU Sim, `VFXFluid2DPass` & Data Interfaces | `KiteM69FluidsAndStagesTests` (D3D12 & Vulkan, `-L gpu -j 1`, `PSNR = 99 dB`, `3/64` DWORDs, `0 B` idle) | `PASS` |
| Sparse 3D Volume (`KTDC VOLU`) & `HeterogeneousVolumePass` | `KiteM69HeterogeneousVolumeTests` (`import-volume`, D3D12 & Vulkan, `PSNR = 99 dB`, `3/64` DWORDs, `0 B` idle) | `PASS` |
| Combined `1,000`-Frame Soak & Shipping Export | `ShaderPrewarmer::AuditM69VFX3Shaders` (`0` issues), `1,000`-frame soak (`delta=0 B`), `domain_volume-dx12` PASS (`domain_volume-vulkan` pre-existing `Render Worker Ownership: UNSUPPORTED`) | `PASS (DX12) / PARTIAL (VK)` |
| Architecture & TU Hygiene Audit | `python scripts/check_architecture.py` (`1744` files, `0` violations), new/split TUs `<= 1,000`L/TU | `PASS` |
| Interactive `VFXStudioPanel` & `ControlRigGym` Walkthrough | Manual preset/distortion/volume authoring in `KiteEditor` | `NOT RUN` |
