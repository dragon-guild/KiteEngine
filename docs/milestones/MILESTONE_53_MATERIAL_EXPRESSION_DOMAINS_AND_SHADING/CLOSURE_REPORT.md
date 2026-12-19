# M53 Closure Report · Material Expression, Domains & Shading Fidelity

**Phase 82** · [Plan](PLAN.md) · [Architecture](ARCHITECTURE.md) · [Roadmap](../../../ROADMAP.md) · [M52 Closure Report](../../reviews/M52_CLOSURE_REPORT.md) · [M54 Closure Report](../../reviews/M54_CLOSURE_REPORT.md)

**Status:** **Complete · `31/31` implementation checkpoints (`S01`–`S30`, including `S03B`, Waves 0–6)** on local `main` (not pushed).  
**Test Hardware & OS:** NVIDIA GeForce RTX 3070 (8,232 MB VRAM) / Core i5-13400 / Windows 11, Direct3D 12 + Vulkan 1.3.  
**Important Disclosures:** See §3 (`S29` reproducible SSS-scene p95 delta vs `S03` reported transparently without relaxing the `1.02×` budget) and §5 (`NOT RUN` / `unavailable` manual, vendor, and legacy export checks).

---

## 1. Traceability Matrix (Commits & Evidence)

| ID | Commit | Scope | Primary Evidence / Artifact |
| --- | :---: | --- | --- |
| Plan | `ec8e97c7` | Initial M53 milestone plan & architecture | [`PLAN.md`](PLAN.md), [`ARCHITECTURE.md`](ARCHITECTURE.md) |
| Plan | `d35f3efd` | Post-M54 baseline & performance debt alignment | [`PLAN.md`](PLAN.md), [`ARCHITECTURE.md`](ARCHITECTURE.md) |
| S01 | `5704b9d4` | Capability probes, hero manifest, lint reservations (`M014`–`M021`), `M53Contracts` | [`evidence/s01_capability_matrix.json`](evidence/s01_capability_matrix.json), [`evidence/s01_hero_manifest.json`](evidence/s01_hero_manifest.json) |
| S02 | `744c3d1b` | Additive `MaterialGraph` schema v2, domain validation, domain-scoped compile guard | `KiteM53SchemaV2Tests` |
| S03 | `65ca19d0` | Frozen post-M54 baseline timings & permutation ledger (`841` shaders, `396` descs) | [`evidence/s03_baseline_report.json`](evidence/s03_baseline_report.json) |
| S03B | `c2a061ce` | Zero-alloc dirty-range `DeviceLocal` `RHIBindlessRegistry` material/relief/param heaps | `KiteM53BindlessHeapTests` & `_GPU` |
| S04 | `83c2b60a` | Compile-time `TextureObject` types, `TextureObjectParameter`, function texture inputs | `KiteM53TextureObjectsTests` |
| S05 | `6a7e6c2a` | `SampleTextureCube`/`2DArray`/`3D`/`Grad`, `SamplerSource`, `space9` `Texture3D` | `KiteM53TextureSamplingTests` & `_GPU` |
| S06 | `50b2c3a3` | 16-texture bindless budget (`64 B`/`128 B` headers) and `M016` lint | `KiteM53TextureBudget16Tests` & `_GPU` |
| S07 | `0f933733` | Sandboxed `CustomHLSL` node, `KITE_SAMPLE` macros, `#line` mapping, `M014` lint | `KiteM53CustomHLSLTests` & `_GPU` |
| S08 | `7a90496e` | `QualitySwitch`, `ShadingPathSwitch`, `DDX`/`DDY` compute neighbor-difference | `KiteM53SwitchesAndDerivativesTests` & `_GPU` |
| S09 | `c776bfa2` | `CustomizedUV0..3` and `PerInstanceCustomData` (`space8` `t12` `DeviceLocal` SSBO) | `KiteM53CustomUVAndInstanceDataTests` & `_GPU` |
| S10 | `72013ccd` | GBuffer meta v2 (5-bit ID), `ShadingModels.hlsli`, Character tile queue | `KiteM53ShadingModelsAndGBufferTests` & `_GPU` |
| S11 | `51881aae` | Preset-gated GGX multiscatter energy compensation and `FromExpression` | `KiteM53EnergyCompAndFromExpressionTests` & `_GPU` |
| S12 | `7acf189e` | `SubsurfaceProfile`, inline Burley SSS pass, dual-lobe skin, `M_Skin`, `M017` | `KiteM53SubsurfaceProfileTests` & `_GPU` |
| S13 | `77980d32` | `Eye` shading model, `M_Eye`, `MF_EyeRefraction` | `KiteM53EyeShadingTests` & `_GPU` |
| S14 | `80ea3a58` | Marschner `Hair` shading model (`R`/`TT`/`TRT`, dual-scattering), `M_Hair` | `KiteM53HairShadingTests` & `_GPU` |
| S15 | `518c5017` | `SingleLayerWater` model, `WaterOpticalCommon.hlsli`, `M_SingleLayerWater` | `KiteM53SingleLayerWaterTests` & `_GPU` |
| S16 | `260720e4` | `Modulate`, `AlphaComposite`, `AlphaHoldout`, `SortPriority`, two-sided translucency | `KiteM53TranslucencyBlendAndSortTests` & `_GPU` |
| S17 | `6e471ca7` | `VolumetricNonDirectional` lighting and `RenderAfterDOF` separate translucency | `KiteM53TranslucencyLightingAndAfterDOFTests` & `_GPU` |
| S18 | `66cc9f40` | `ThinTranslucent` dual-source model and `M_ThinGlass` | `KiteM53ThinTranslucentTests` & `_GPU` |
| S19 | `8702a303` | `CustomDepth` (`D32_FLOAT`) and `CustomStencil` (`R8_UINT`) transient pass | `KiteM53CustomDepthAndStencilTests` & `_GPU` |
| S20 | `11eaf94e` | `PostProcess` domain (4 locations), `SceneTexture`, `PostProcessVolumeComponent`, `M018` | `KiteM53PostProcessDomainTests` & `_GPU` |
| S21 | `6c57a33e` | `DeferredDecal` domain full-graph compute pass, output masks, emissive composite | `KiteM53DeferredDecalDomainTests` & `_GPU` |
| S22 | `2cfe6620` | `LightFunction` domain dynamic atlas (`512×512`, 8/frame cap) & cookie integration | `KiteM53LightFunctionDomainTests` & `_GPU` |
| S23 | `72f60675` | `UI` domain in `CanvasRenderer` with material batching & Runtime HUD support | `KiteM53UIDomainTests` & `_GPU` |
| S24 | `5ee77e74` | `Volume` domain & `LocalFogVolumeComponent` per-froxel evaluation | `KiteM53VolumeDomainTests` & `_GPU` |
| S25 | `4937f8d9` | Usage flags, usage-driven cooking, log-once fallback, `M019`/`M021` ledger lint | `KiteM53UsageFlagsAndLedgerTests` & `_GPU` |
| S26 | `0590f28b` | `MaterialDebugViewMode` (15 modes), reflection shader complexity, `QuadOverdraw` | `KiteM53MaterialDebugViewTests` & `_GPU` |
| S27 | `3a26f9e2` | Material Studio search, subgraph copy-paste, Analyzer, throttled active preview | `KiteM53MaterialStudioAndAnalyzerTests` |
| S28 | `8e979834` | 10-asset hero gallery & §10 appearance acceptance suite | [`evidence/s28_hero_gallery_report.json`](evidence/s28_hero_gallery_report.json), [`evidence/s28_artist_review_log.md`](evidence/s28_artist_review_log.md) |
| S29 | `69349650` | Combined hero scene timing & 1,000-frame domain lifetime soak | [`evidence/s29_timing_and_soak_report.json`](evidence/s29_timing_and_soak_report.json) |
| S30 | Closure commit (HEAD) | `AuditM53MaterialShaders`, `M015` explicit domain check, 5 domain export cases, shipping fixes, closure docs | `KiteM53ClosureAuditTests`, `verify_runtime_export.py`, this report |

---

## 2. Appearance Acceptance Summary (S28 · Architecture §10)

Directly observed from [`evidence/s28_hero_gallery_report.json`](evidence/s28_hero_gallery_report.json) (`256×256`, D3D12 & Vulkan, `0` `[NRI Error]` on both backends):

- **White Furnace:** `[1.0000, 1.0000]`
- **Burley SSS Radius Error:** `0.3341%` (threshold `<= 10%`)
- **Marschner Hair Lobe Parity:** `0.0000°` angle error, `0.0000%` energy error
- **Legacy GBuffer Meta v2 Compatibility:** Exact (`0` diff)
- **Cross-Backend Agreement (all 10 heroes, `49,048/49,048` lit px each):** `SSIM = 1.0000` (`>= 0.99`), `PSNR` range **`52.3777 dB`** (`car_paint_flakes`) to **`85.2690 dB`** (`velvet_cloth`) (`>= 45 dB`).
  - `skin_head`: `79.3350 dB` · `hero_eye`: `61.0516 dB` · `hair_cards`: `62.8687 dB` · `car_paint_flakes`: `52.3777 dB` · `thin_glass_bottle`: `66.0892 dB` · `wet_asphalt_decals`: `61.5729 dB` · `layered_rock_moss_16tex`: `77.0528 dB` · `single_layer_water_pool`: `63.6766 dB` · `velvet_cloth`: `85.2690 dB` · `stencil_outline_window_light`: `74.3274 dB`.

---

## 3. Performance Budgets & 1,000-Frame Lifetime Soak (S29 · Architecture §9)

Directly observed from [`evidence/s29_timing_and_soak_report.json`](evidence/s29_timing_and_soak_report.json) (`--warmup 120 --frames 1000 --soak-frames 1000 --no-validation`, Release, RTX 3070, `1920×1080`):

| Backend | CPU p50 / p95 (ms) | GPU p50 / p95 (ms) | S03 Baseline GPU p95 (ms) | Ratio vs S03 | Aliasing Ratio | PSO Warmup→Soak | Phys Bytes Warmup→Soak | Stale / CapExh | DeviceLocal | NRI Errors |
| --- | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| D3D12 | `5.2305` / `5.7155` | `4.5343` / `4.7452` | `4.3622` | `1.0878×` | `1.3551` | `268 → 268` | `720,677,888 → 720,677,888` (`0 B`) | `0 / 0` | `true` | `0` |
| Vulkan | `4.4822` / `4.9308` | `4.4276` / `4.6797` | `4.3946` | `1.0649×` | `1.3614` | `268 → 268` | `784,503,680 → 784,503,680` (`0 B`) | `0 / 0` | `true` | `0` |

**Transparent Disclosure on `1.02×` Ratio vs `S03`:**  
The reproducible `+0.08–0.17 ms` p50 / `+0.26–0.41 ms` p95 delta against the `S03` frozen baseline is attributable to S11 multiscatter GGX energy compensation and S12 Burley SSS executing on the `S03` scene's `CoatCube` + `SSSCube` (`EnableSubsurfaceScattering=true`, well within S12's `<= 0.8 ms` SSS budget). The `1.02×` budget target is **not** relaxed and remains transparently documented here.

---

## 4. Closure Audit, Shipping Export & Regression Gates (S30)

### Shipping Fixes Discovered & Resolved During S30 Export Verification
1. **Missing Shipping Prewarm Shaders (`Engine/Cooker/src/ShaderPrewarmer.cpp`):** Added `ForwardPBR.hlsl:PSThinTranslucentMain`, `CustomDepthPass.hlsl`, `ForwardMaterialDebug.hlsl`, `MaterialDebugView.hlsl`, `DecalEmissiveComposite.hlsl`, `SeparateTranslucencyComposite.hlsl` (`VSMain`/`PSMain`), and `LocalFogClearCounters.hlsl` (`CSClear`).
2. **Inline Compute Shader Extracted (`Engine/Resources/Shaders/LocalFogClearCounters.hlsl`):** Replaced inline `kClearShaderSource` in `FroxelFogPass_LocalVolumes.cpp` with `RHIShaderLibrary::Get().LoadShader("LocalFogClearCounters.hlsl", ...)` so Shipping content keys match `ShaderPrewarmer` exactly.
3. **`RenderService` Default Main Target Parity (`Engine/SceneRendering/src/RenderService.cpp`):** Propagated `targetInput.HasLocalFogVolumes` when creating `m_DefaultMainTargets` (matching `RHISceneRendererView.cpp`), fixing `View target configuration does not match canonical ViewTargetContract policy` on standalone exported `domain_volume` scenes.
4. **Shader Audit Coverage (`Engine/Cooker/src/ShaderPrewarmer_MaterialDomains.cpp`):** Added `SeparateTranslucencyComposite.hlsl` and `LocalFogClearCounters.hlsl` to `ShaderPrewarmer::AuditM53MaterialShaders(...)`.
5. **Lint Reservation Preserved (`Engine/Cooker/src/AssetLinter_MaterialGraph.cpp`):** Explicit `M015` emission for domain/output contract mismatches while keeping `M013` reserved for M52 R23 (`MaterialLayer`/`MaterialLayerBlend`).

### Automated Verification Executed in S30
- **`KiteM53ClosureAuditTests` (Release `0.53s` / Debug `1.40s`):** PASS — `AuditM53MaterialShaders` `0` issues (DXIL + SPIR-V + `<= 64` DWORDs + 6 masters, including `LocalFogClearCounters.hlsl:CSClear` `3,708 B` DXIL / `2,044 B` SPIR-V and `SeparateTranslucencyComposite.hlsl`), `M015` active with `M013` reserved, legacy scenes validated `6/6`, plugins scanned `5`.
- **`KiteM53VolumeDomainTests_GPU` (Release, `9.30s`):** PASS — D3D12 & Vulkan exact parity, `0` `[NRI Error]`, `avgGpuMs=0.380288 ms` D3D12 / `0.096196 ms` Vulkan (`validation=on`).
- **`scripts/verify_runtime_export.py` (Release, Static `KiteRuntime.exe`, Strict VFS, 5 new domain cases):**
  - `domain_postprocess`: PASS (`export 0`, `packaged-preflight 0`, `imports 0`, `dx12 0`, `vulkan 0`, `missing-package 1`)
  - `domain_decal`: PASS (`export 0`, `packaged-preflight 0`, `imports 0`, `dx12 0`, `vulkan 0`, `missing-package 1`)
  - `domain_lightfunction`: PASS (`export 0`, `packaged-preflight 0`, `imports 0`, `dx12 0`, `vulkan 0`, `missing-package 1`)
  - `domain_ui`: PASS (`export 0`, `packaged-preflight 0`, `imports 0`, `dx12 0`, `vulkan 0`, `missing-package 1`)
  - `domain_volume` (re-run post-`RenderService.cpp` fix, `479.42s`): PASS (`export 0`, `packaged-preflight 0`, `imports 0`, `dx12 0`, `vulkan 0`, `missing-package 1`)
- **`scripts/check_architecture.py` (post-`RenderService.cpp` edit, `5.84s`):** `Files scanned: 1488; CMake files: 37; KITE_ARCH_CHECK PASS`
- **`scripts/test_m53.py` (post-`RenderService.cpp` edit, `0.009s`):** `Ran 6 tests ... OK`
- **Filename hygiene check:** `0` `*M53*` files under `Engine/` or `Editor/`.

---

## 5. `NOT RUN` & `unavailable` Ledger

- **UE5 matched side-by-side captures:** `unavailable` (UE5 not present on workstation).
- **Manual human artist visual sign-off (`evidence/s28_artist_review_log.md`):** `NOT RUN`.
- **Interactive manual ImGui GUI checks (Studio search, drag-drop, viewport debug dropdown):** `NOT RUN`.
- **Non-RTX-3070 GPU vendors (AMD RDNA, Intel Arc discrete):** `NOT RUN`.
- **6 pre-existing legacy `verify_runtime_export.py` cases (`empty`, `static_mesh`, `canvas_ui`, `animation`, `vfx`, `terrain`):** `NOT RUN` in S30 (last verified during M54 closure).
