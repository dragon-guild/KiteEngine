# Milestone 69 — Visual FX 3.0 Closure Report

- **Milestone:** `M69` (`Phase 98.0`–`98.4`)
- **Status:** **Complete (`20/20` checkpoints)**
- **Scorecard:** [`M69_VFX_3_0_SCORECARD.md`](M69_VFX_3_0_SCORECARD.md)
- **Plan / Architecture:** [`PLAN.md`](../milestones/MILESTONE_69_VFX_3_0_SHADOWS_DISTORTION_AND_FLUIDS/PLAN.md) · [`ARCHITECTURE.md`](../milestones/MILESTONE_69_VFX_3_0_SHADOWS_DISTORTION_AND_FLUIDS/ARCHITECTURE.md)

---

## 1. Delivered Batches & Commit History

| Batch | Checkpoints | Commit | Summary |
| :--- | :--- | :--- | :--- |
| `M69-A0` | `C69-01`, `C69-02` | `5987909ca` | Shadowed volumetric particles (`CascadeShadowAtlas`/`LocalShadowAtlas`/`CloudShadowMap`) & `ParticleShadingModel::SixPointLightmap` (`21/64` DWORDs); split `VFXTranslucentPass_Pipelines.cpp`. |
| `M69-A1` | `C69-03`, `C69-04` | `fc77d36a1` | Native zero-graph `HeatDistortion` in `VFXParticleUber.hlsl`, auto-triggered `VFXOpaqueColorCopy`, and `KiteM69ShadingAndDistortionTests` (D3D12/Vulkan `99 dB` PSNR). |
| `M69-B0` | `C69-05`, `C69-06` | `d706090d1` | Default-on async `MaterialGraph` compilation (`IsPlaceholder` fallback + `PrewarmVFXMaterialGraph`), `Particles`-only shader pruning (`6` vs `23`), and `VFXTranslucentPass_GraphDraws.cpp` resource caching. |
| `M69-B1` | `C69-07`, `C69-08` | `e956f808c` | Legacy `BurstCount` auto-normalization, `V005`–`V008` lint, `KiteCooker vfx-inspect`, 5 new native studio presets, and `KiteM69GraphPerfAndLintTests`. |
| `M69-C0` | `C69-09`, `C69-10` | `c447d07d6` | 3-stage GPU sim (`VFXGpuStageConfig`, `VFXNeighborGridCS.hlsl`), opt-in `VFXFluid2DPass` (`VFXFluid2DCS.hlsl`, `0 B` idle, `3/64` DWORDs); fixed pre-existing AgilitySDK `[1417] SyncBefore = NONE` via `RecordDispatchIndirect`. |
| `M69-C1` | `C69-11`, `C69-12` | `b38c426ed` | Terrain/Water/Skeletal GPU Data Interface hooks (`VFXGpuDataInterfaceContext`, `u_ReservedM39`), Vulkan non-colliding `u4..u6` + `[[vk::image_format]]` + `m_DescPool.Bind`, and `KiteM69FluidsAndStagesTests` (`99 dB` PSNR). |
| `M69-D0` | `C69-13`, `C69-14` | `e8bcd80b0` | `AssetKind::VolumeSequence`, pure-CPU `VFXVolumeSequence` (`KTDCVOLU` v1 `8x8x8` sparse bricks, `R8`/`FP16`), `VolumeImporter` + `KiteCooker import-volume`, `HeterogeneousVolumeRaymarch.hlsl`, and lazy `HeterogeneousVolumePass` (`0 B` idle, `3/64` DWORDs). |
| `M69-D1` | `C69-15`, `C69-16` | `b872d8576` | Studio `Volume Sequence (3D Sparse)` inspector controls & default-off `VFXVolumeBricks` toggle, `V008` header/reference lint, HLSL 2021 `select(...)` fix, and `KiteM69HeterogeneousVolumeTests` (`99 dB` PSNR). |
| `M69-E0` | `C69-17`, `C69-18` | `556a20231` | `ShaderPrewarmer::AuditM69VFX3Shaders` (`14` entry points × DXIL+SPIR-V, `0` issues), cooked `VOL_ImpactFirePlume.kitevol` (`477/1024` bricks, `492532 B`), upgraded `ControlRigGym` VFX 3.0 assets (`0 errors, 0 warnings` lint). |
| `M69-E1` | `C69-19`, `C69-20` | *(this commit)* | Added `VFXNeighborGridCS.hlsl`, `VFXFluid2DCS.hlsl`, and `HeterogeneousVolumeRaymarch.hlsl` to `ShaderPrewarmer.cpp` Strict VFS prewarm inventory (caught by `verify_runtime_export.py`!), completed `1,000`-frame `0 B` soak, architecture audit, Scorecard & Closure Report. |

---

## 2. Notable Fixes Discovered During Execution

1. **AgilitySDK `[1417] SyncBefore = NONE` on `VFXSim_SimDispatchArgs` (`M69-C0`):** Pre-existing D3D12 Enhanced Barrier bug in `VFXSimulationPass_RecordAndReadback.cpp` caused by `cmd.DispatchIndirect` widening `NONE -> ArgumentBuffer` on `AsyncCompute`. Replaced 3 calls with `cmd.RecordDispatchIndirect(...)`, eliminating all `[NRI Error]` messages in `KiteM39GpuParityAndCurvesTests_GPU`.
2. **Vulkan SPIR-V Resource Binding & Storage Image Format (`M69-C1`):** Added `m_DescPool.Bind(cmd.GetNative())`, non-overlapping `u4..u6` registers, single-slot descriptor ranges, and `[[vk::image_format("rgba16f")]]` / `[[vk::image_format("r32f")]]` in `VFXFluid2DCS.hlsl`, lifting Vulkan parity from validation errors to **`99 dB` PSNR**.
3. **Strict VFS Shipping Prewarm Inventory (`M69-E1`):** `verify_runtime_export.py` (`domain_volume`) caught that `VFXNeighborGridCS.hlsl`, `VFXFluid2DCS.hlsl`, and `HeterogeneousVolumeRaymarch.hlsl` were missing from `ShaderPrewarmer.cpp`'s engine inventory, causing `CSFluidSplat` cache miss when runtime DXC fallback is disabled. Adding all 3 (`11 × 2 = 22` new `.kiteshader` blobs) resolved all M69 shader misses in `domain_volume-dx12` and `domain_volume-vulkan`.

---

## 3. Residual Risks & `NOT RUN` Items

- **`domain_volume-vulkan` Shipping player (`worker=on`):** Failed due to a pre-existing platform limitation (`Render Worker Ownership: UNSUPPORTED` on Vulkan), **not** an M69 shader or pass issue — all `271` pipelines including `VFXFluid2DPass` and `HeterogeneousVolumePass` initialized with `0` shader misses.
- **Interactive Editor GUI Walkthrough (`NOT RUN`):** Manual authoring of `VFXStudioPanel` presets, `HeatDistortion`, `Volume Sequence` playback, `VFXVolumeBricks`, and `ControlRigGym` cannon firing was not performed interactively in this headless session.
- **Second-Vendor GPU Verification (`NOT RUN`):** Executed on NVIDIA GeForce RTX 3070 only; AMD/Intel discrete GPU validation remains pending.
- **Pre-existing Oversize TUs:** New/split M69 TUs are all `<= 1,000`L/TU; pre-existing monolithic files (`MaterialGraphProgram.cpp`, `RHISceneRenderer.cpp`, `RHISceneRendererPasses_RouteAndTargets.cpp`, `SceneExtraction_Materials.cpp`, `SceneExtraction_SkeletalAndVFX.cpp`, `Test_M51MaterialScorecard.cpp`, `Tools/KiteCooker/src/Main.cpp`) remain candidates for future decomposition outside M69 scope.

---

## 4. Next Steps

With **M69 (Visual FX 3.0)** closed, [`ROADMAP.md`](../../ROADMAP.md) advances cleanly to **M70 (Destruction 1.0: Offline Voronoi Fracture, Hierarchical Connectivity Clusters & Jolt `DEBRIS`)**, which directly consumes M69's shadowed dust, `HeatDistortion`, and `VFXOutputKind::Mesh` debris VFX paths.
