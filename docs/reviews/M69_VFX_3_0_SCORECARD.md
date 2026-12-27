# Milestone 69 — Visual FX 3.0 Scorecard

- **Milestone:** `M69` (`Phase 98.0`–`98.4` — Visual FX 3.0: Shadowed Volumetrics, Heat Distortion, MaterialGraph Performance & Fluids)
- **Status:** **Complete (`20/20` checkpoints across 5 Waves / 10 Batches `M69-A0`..`M69-E1`)**
- **Hardware / Toolchain:** Windows 11, MSVC `19.44.35228.0`, Ninja Multi-Config (`Release`), `sccache`, NVIDIA GeForce RTX 3070 (`8232 MB`, D3D12 AgilitySDK v1.619.6 + Vulkan 1.4/1.3)
- **Verification Date:** `2026-12-27`

---

## 1. Automated Verification Matrix

| Gate | Target / Command | Observed Result |
| :--- | :--- | :--- |
| **M39 Regression Parity (CPU + GPU)** | `KiteM39GpuParityAndCurvesTests` (`-L cpu -j 8` & `_GPU -L gpu -j 1`) | **PASS** — CPU `0.05s`; GPU `11.26s` (D3D12 err `3.99775e-05 m`, Vulkan err `4.1496e-05 m`, `0` `[NRI Error]`) |
| **Shadowed Particles, `SixPointLightmap` & `HeatDistortion`** | `KiteM69ShadingAndDistortionTests` (CPU + GPU D3D12 & Vulkan) | **PASS** — CPU `0.05s`; GPU `9.16s` (`RootSig = 21/64` DWORDs; `ShadowLuma=2.50698` vs `UnshadowLuma=24.3066`; `SixPtPos=15.8352` vs `SixPtNeg=9.49707`; `DistortVsBasePSNR=37.5568 dB`; **D3D12-vs-Vulkan PSNR `99 dB`** across all 3 modes; `0` `[NRI Error]`) |
| **Async MaterialGraph, Prepare Cache & `V005`–`V008` Lint** | `KiteM69GraphPerfAndLintTests` (CPU + GPU) | **PASS** — CPU `0.75s` (`Particles`-only = `6` vs Full = `23` shaders, `74%` pruning, legacy burst auto-normalization, `V005`–`V008`, `vfx-inspect`); GPU `6.38s` (`64`-particle avg frame time `2.97156 ms`, `0` `[NRI Error]`) |
| **Multi-Stage GPU Sim, `VFXFluid2DPass` & Data Interfaces** | `KiteM69FluidsAndStagesTests` (CPU + GPU D3D12 & Vulkan) | **PASS** — CPU `0.16s` (`20` DXIL+SPIR-V compute entry points, `VFXGpuStageConfig` round-trip); GPU `3.01s` (idle VRAM `0 B`, `RootSig = 3/64` DWORDs, `MaxSpeed=20.9963`, `MaxDensity=0.989746`, `VRAM=786432 B`, **D3D12-vs-Vulkan PSNR `99 dB`**, `0` `[NRI Error]`) |
| **Sparse 3D Volume (`KTDC VOLU`), `import-volume`, `V008` & `HeterogeneousVolumePass`** | `KiteM69HeterogeneousVolumeTests` (CPU + GPU D3D12 & Vulkan) | **PASS** — CPU `0.19s` (`R8` `122/256` bricks, `occ=0.476562`, `126028 B`; `FP16` `250956 B`; blackbody monotonicity; `VolumeImporter::Import`; `V008` corrupt header caught; `ShaderPrewarmer::AuditM69VFX3Shaders` `0` issues across `14` entry points × DXIL+SPIR-V); GPU `2.98s` (idle VRAM `0 B`, `RootSig = 3/64` DWORDs, `MaxLuma=2.05485`, `MinTransmittance=0.0709839`, `OccludedMaxLuma=0`, `VRAM=163844 B`, **D3D12-vs-Vulkan PSNR `99 dB`**, `0` `[NRI Error]`) |
| **Combined `1,000`-Frame VFX 3.0 Soak** | `KiteM69HeterogeneousVolumeTests.exe --gpu-only --soak-frames 1000` | **PASS** — `3.92s`, `warmupVRAM=950276 B`, `endVRAM=950276 B`, **`delta=0 B`**, `0` `[NRI Error]` |
| **`ControlRigGym` Asset Lint & Volume Cook** | `KiteCooker import-volume` + `KiteCooker lint --project Samples/ControlRig/ControlRig.kiteproj` | **PASS** — `VOL_ImpactFirePlume.kitevol` (`32x32x32`, `16` frames, `477/1024` active bricks, `492532 B`, `0.14s`); `KiteCooker lint`: **`0 errors, 0 warnings`** (`71` reachable, `0` editor-only excluded); `vfx-inspect --format json` clean |
| **Strict VFS Shipping Export (`domain_volume`)** | `python scripts/verify_runtime_export.py --output build/m69_export_verify --cases domain_volume --configuration Release build/Editor/Release/KiteEditor.exe` | **PARTIAL** — Export/Pack **PASS** (`905` prewarmed `.kiteshader` blobs incl. `22` new M69 DXIL+SPIR-V misses packed into `Data.kitepak`, `1059` entries, `43401 KB`); `domain_volume-dx12` **PASS** (`5` frames presented, `0` shader misses); `domain_volume-vulkan` **FAILED** (pre-existing `Render Worker Ownership: UNSUPPORTED` on Vulkan with `worker=on`; `RHISceneRenderer` initialized all `271` pipelines incl. `VFXFluid2DPass` & `HeterogeneousVolumePass` with `0` shader misses) |
| **Architecture Audit** | `python scripts/check_architecture.py` | **PASS** — `Files scanned: 1744; CMake files: 41; KITE_ARCH_CHECK PASS` (`0` violations) |
| **TU Line-Count Audit** | All M69 added/split `.cpp`/`.hpp` files (`57` files touched) | **PASS** for all new/split TUs (`<= 1,000`L/TU); pre-existing >1,000L monoliths (`MaterialGraphProgram.cpp`, `RHISceneRenderer.cpp`, `RHISceneRendererPasses_RouteAndTargets.cpp`, `SceneExtraction_Materials.cpp`, `SceneExtraction_SkeletalAndVFX.cpp`, `Test_M51MaterialScorecard.cpp`, `Tools/KiteCooker/src/Main.cpp`) received only minimal hook edits |
| **Interactive Editor `VFXStudioPanel` & `ControlRigGym` GUI Walkthrough** | Manual authoring in `KiteEditor` | **`NOT RUN`** (headless CLI/test session) |
| **Second-Vendor GPU (AMD / Intel discrete)** | Non-NVIDIA GPU parity check | **`NOT RUN`** (only NVIDIA RTX 3070 available) |

---

## 2. Key Technical Metrics Summary

- **Root Signature Budgets:**
  - `VFXTranslucentPass` (with `CascadeShadowAtlas`, `LocalShadowAtlas`, `CloudShadowMap`, `SixPointLightmap`, `HeatDistortion`): **`21/64` DWORDs**
  - `VFXFluid2DPass`: **`3/64` DWORDs** (non-colliding `t0..t3`, `u4..u6`, `s0` in `space1`)
  - `HeterogeneousVolumePass`: **`3/64` DWORDs** (non-colliding `t0`, `t1`, `u2`, `s0` in `space1`)
- **Cross-Backend Parity (D3D12 vs Vulkan 1.3):**
  - Shadowed smoke: **`99 dB` PSNR**
  - `SixPointLightmap`: **`99 dB` PSNR**
  - Native `HeatDistortion`: **`99 dB` PSNR**
  - `VFXFluid2DPass` density: **`99 dB` PSNR**
  - `HeterogeneousVolumePass` luma: **`99 dB` PSNR**
- **Idle / Zero-Overhead Guarantees:**
  - `VFXFluid2DPass` disabled VRAM: **`0 B`**
  - `HeterogeneousVolumePass` disabled VRAM: **`0 B`**
  - `Particles`-only MaterialGraph pruning: **`6` vs `23` shaders (`74%` reduction)**
- **Engine Isolation:** `0` RHI/Physics/ImGui leakage in `Engine/VFX` (`KITE_ARCH_CHECK PASS`), `KITE_SCRIPT_ABI_VERSION == 5`, `SDK::Version == 1`.
