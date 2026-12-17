# M53 · Material expression, domains and shading fidelity

**Phase 82** · [Roadmap](../../../ROADMAP.md) · [Architecture](ARCHITECTURE.md) · [M52 plan](../MILESTONE_52_MATERIAL_QUALITY_AND_PERFORMANCE/PLAN.md) · [M52 closure report](../../reviews/M52_CLOSURE_REPORT.md) · [M54 closure report](../../reviews/M54_CLOSURE_REPORT.md) · [M51 gap review](../../reviews/M51_MATERIAL_GAP_REVIEW.md)

**In progress · 9/31 commits (`S01`–`S08` complete).** M52 makes the current surface material correct, calibrated and affordable. M53 adds what artists need to build UE5-class materials: texture objects and custom code, material domains beyond surfaces, and the shading models that carry character and environment hero assets. Release requires reviewed hero captures and measured budgets. M53 does not claim full UE5 parity.

**First deliverable.** A human head with SubsurfaceProfile skin, eyes and hair cards, and a wet street with graph decals and a post-process outline, rendered on both backends under the M52 calibrated rig and approved in artist review.

| Gap at `b45a2237` | Decision |
|---|---|
| The graph document has no domain, blend-mode extension or usage fields. | Additive schema v2. v1 files stay byte-identical. S02. |
| Pins carry only `Float`–`Float4` and `MaterialAttributes`. M54 added `g_MaterialGraphParamHeap`, `TextureCube`, and `Texture2DArray` in `space9`, but texture objects, `Texture3D` in `space9`, `Texture2DArray` VisBuffer compute eligibility, and a 16-texture budget are still missing. | Compile-time texture objects, `Texture3D` in `space9` (`t1024`), VisBuffer `Texture2DArray` support, 16-texture budget via `g_MaterialGraphParamHeap`. S04–S06. |
| No custom HLSL node. | Sandboxed node with typed pins and macro-based sampling. S07. |
| Six shading models, 3-bit GBuffer ID with two free values (`VisibilityBufferData.hpp` out of sync with HLSL `0..5`). `DefaultLit` GGX energy compensation exists, but `ClearCoat`/RT parity, preset toggle, and white-furnace tests are missing. | Sync C++/HLSL metadata, 5-bit ID in the existing fp16 channel, preset-gated energy compensation (`DefaultLit`, `ClearCoat`, RT) + white-furnace test, Subsurface Profile, Eye, Hair and Single Layer Water. S10–S15. |
| Decals reduce graphs to a fixed record. No post-process, light function, UI or volume domain. | Full graph execution per domain on existing passes, preserving M54 transient VRAM aliasing lifetimes. S19–S24. |
| No usage flags, shader complexity view, node search or clipboard (`M013` already owned by M52 R23); `RHIBindlessRegistry` flushes `HostUpload` buffers with temp vectors and full-`1 MB` fallback. | Zero-alloc dirty-range `DeviceLocal` bindless heap (`S03B`), domain-scoped shader compilation (`S02`), usage-driven permutations (`M014`–`M021`), view modes, Studio UX & active-preview throttling (`S25`–`S27`). |

## 1. Prerequisites and order

- All M52 technical prerequisites (`R02`, `R10`, `R12`, `R17`–`R19`, `R23`) and M54 bindless/aliasing infrastructure (`P09`–`P24`) are already merged on mainline. M52 Wave 2 manual visual promotion and M50 open-world pacing remain tracked independently.
- Preserve M54 invariants at every wave: `16 B` root constants and `space0_updates = 1`, `<= 64` root DWORDs, M54 transient VRAM aliasing (`RenderFrameBlackboard` / `RenderGraph` lifetime declarations), domain-scoped shader compilation (non-Surface domains skip Surface stages), zero new mid-frame WDDM `AsyncCompute` submits on D3D12, zero new runtime `RHIDevice::WaitIdle()`, `check_architecture.py` (`0` violations), and modular TU splits (do not grow already-oversize `> 1,000`-line files such as `MaterialGraphHLSL.cpp`, `BuiltinMaterialLowerings.cpp`, `SurfaceLightingCommon.hlsli`, `MaterialGraphStudioPanel.cpp`, or `MaterialInstanceEditorPanel.cpp`).
- Visual acceptance for any checkpoint uses the M52 R10 calibration and R12 gallery tooling. Timing gates use the M52 R02 instrumentation. S26 reads M52 R19 compiler reflection.
- Each row below is one reviewable commit with its own test or evidence. The planning commit is excluded. Finish a wave before promoting the next. Register tests as `KiteM53*Tests` with labels `m53` plus `cpu` or `gpu`. Never commit licensed source packs, private captures, workstation paths or generated output.

| Wave | Priority | Checkpoints | Required outcome |
|---|---|---|---|
| 0 · Contracts & Heap Hardening | P0 | S01–S03, S03B | Confirmed gaps, schema v2, frozen budgets, `DeviceLocal` bindless heap |
| 1 · Expression | P0 | S04–S09 | Texture objects, sampling, budget, custom code, switches, custom UVs and data |
| 2 · Shading | P0 | S10–S15 | GBuffer meta v2, energy compensation, skin, eye, hair, water |
| 3 · Translucency | P0 | S16–S18 | Blend modes, lighting modes, thin glass |
| 4 · Domains | P0/P1 | S19–S24 | Custom depth, post process, decal, light function, UI, volume |
| 5 · Tooling | P1 | S25–S27 | Usage flags, view modes, Studio UX |
| 6 · Release | P0 | S28–S30 | Hero gallery, budgets, shipping and closure |

## 2. Commits and acceptance

### Wave 0 · Confirm the gaps and freeze the targets

| ID | Commit scope | Evidence required before merge |
|---|---|---|
| [x] S01 | Publish the capability matrix from [architecture §1](ARCHITECTURE.md#1-baseline-and-dependencies) with a runtime probe for each listed gap at `b45a2237`. Add the hero manifest: source, license class, hashes, intended model and domain. Reserve lint codes `M014`–`M021` (preserving M52 R23's `M013`). Add `scripts/test_m53.py` contracts. | **Complete:** [`s01_capability_matrix.json`](evidence/s01_capability_matrix.json) (15 live probes), [`s01_hero_manifest.json`](evidence/s01_hero_manifest.json) (10 heroes, 0 licensed bytes), `M53Contracts` + `KiteM53CapabilityProbeTests` PASS (Release & Debug), `KITE_ARCH_CHECK PASS`. |
| [x] S02 | Schema v2: `Domain`, `BlendMode`, `Usage`, translucency, post-process and decal blocks. Domain-specific validation of outputs/inputs and domain-scoped `MaterialGraphProgram` compilation (non-Surface domains skip Surface stages). | **Complete:** `MaterialGraphSchemaV2.cpp` + `MaterialGraph.cpp` + `MaterialInstance.cpp` (`MG_DOMAIN_*` validation & instance domain lock) + `MaterialGraphProgram.cpp` domain guard; `KiteM53SchemaV2Tests` (canonical v1 idempotency + SemanticKey parity across 10 committed graphs, v2 round-trip, rejections, 0 Surface descs on non-Surface domains) PASS in Release & Debug; `M52MaterialLayersTests` & `M52InstanceLayerStackTests` PASS. |
| [x] S03 | Measure the post-M54 pre-M53 baseline for every row of [architecture §9](ARCHITECTURE.md#9-performance-budgets), M54 `space0_updates`/transient aliasing telemetry, and the permutation ledger for built-in masters and Sandbox (`841`-shader prewarm baseline). Freeze the targets. | **Complete:** [`s03_baseline_report.json`](evidence/s03_baseline_report.json) (`396` permutation descs across `8` builtin+Sandbox materials; `1920×1080` `1000`-frame Release D3D12 `gpu_p95=4.362 ms` `aliasRatio=1.355x` / Vulkan `gpu_p95=4.395 ms` `aliasRatio=1.361x`, `0` NRI errors); `KiteM53BaselineAndLedgerTests` + `_GPU` PASS in Release & Debug. |
| [x] S03B | `RHIBindlessRegistry` zero-alloc dirty-range `DeviceLocal` Material/Relief/Param Heap (`FlushMaterialHeapLocked` persistent staging ring + dirty-range GPU copy, removing per-flush temp `std::vector`s and full-`1 MB` fallback re-upload ahead of `S06`/`S09`/`S12`). | **Complete:** `RHIBindlessRegistry` allocates Material/Relief/Param heaps in `DeviceLocal` memory with a `4 MB` persistent mapped `HostUpload` staging ring and coalesced dirty-range copies hooked into `RecordMaterialHeapUploads`; `KiteM53BindlessHeapTests` & `_GPU` PASS in Release & Debug (`0` steady-state allocs, `160 B` material + `64 B` param dirty copy, `1,000`-frame create/update/retire soak `stale=0`, `0` `[NRI Error]`, D3D12/Vulkan `PSNR=120 dB`); `KiteM54BindlessMaterialAndTerrainTests_GPU` & `KiteM26ResolveAndMaterialsTests` PASS. |

### Wave 1 · Let artists express it

| ID | Commit scope | Evidence required before merge |
|---|---|---|
| [x] S04 | Texture object types, `TextureObjectParameter`, texture inputs for functions, instance overrides. | **Complete:** `MaterialValueType` extended with `Texture2D`/`Texture2DArray`/`TextureCube`/`Texture3D`; `MaterialGraphTextureObjects.cpp` + `TextureObject`/`TextureObjectParameter` + `SampleTexture2D`/`SampleTexture2DLOD` object-pin signatures + `MaterialFunction` texture inputs + `MaterialInstance` `TextureOverrides` with zero `CompilerKey`/`SemanticKey` change; `KiteM53TextureObjectsTests` (Release `85.56 s` & Debug `5.26 s`, DXIL & SPIR-V, function parity, slot deduplication `1`, `Branch`/arithmetic/`Lerp`/mismatch rejections, legacy v1 parity), `M53Contracts`, `KiteM53CapabilityProbeTests`, `KiteM53SchemaV2Tests`, `KiteMaterialGraphNodesTests`, `M52MaterialLayersTests`, `M52InstanceLayerStackTests` PASS; `KITE_ARCH_CHECK PASS`. |
| [x] S05 | `SampleTextureCube`, `SampleTexture2DArray`, `SampleTexture3D`, `SampleTextureGrad`, per-node `SamplerSource` with shared samplers; reuse `space9` `TextureCube`/`Texture2DArray`, add bounded `Texture3D` (`t1024, space9`, D3D12 SM 6.x safe), and lift `MG_BINDLESS_TEXTURE2DARRAY` VisBuffer compute opt-out for generic `SampleTexture2DArray`. | **Complete:** Modular `BuiltinMaterialSamplingNodes.cpp` + `MaterialGraphHLSL.cpp` (`SampleTextureCube`, `SampleTexture2DArray`, `SampleTexture3D`, `SampleTextureGrad`, `SamplerSource` `FromAsset`/`Wrap`/`Clamp`/`Mirror`/`SharedWrap`/`SharedClamp`, `UniqueSamplerCount` `10->2`, unblocked single-sample `2DArray` VisBuffer compute while keeping `TerrainSplatBlend` opted out), bounded `space9` `Texture3D` (`t1024`) + `SamplerLinearMirror`/`SamplerPointMirror` + `ForwardOpaquePass` `rangeNum=4` root-DWORD preservation (`<= 64`) + `MaxTexturesCube=64` across Tier 1/2; `KiteM53TextureSamplingTests` (`3.70s` Rel / `9.94s` Dbg) & `_GPU` (`14.80s` Rel / `30.97s` Dbg, D3D12 & Vulkan Forward+VisBuffer pixel parity, `0` `[NRI Error]`), `KiteM53CapabilityProbeTests` (`15/15`), `KiteM53BindlessHeapTests_GPU`, `KiteM54BindlessMaterialAndTerrainTests_GPU`, `M53Contracts`, and `KITE_ARCH_CHECK PASS`. |
| [x] S06 | Raise the bindless budget from 8 to 16 atop `S03B`'s dirty-range `DeviceLocal` `g_MaterialGraphParamHeap` (`64 B` header for `<= 8` textures, `128 B` for `9–16`). Fixed-slot routes fit or reject with `M016`. | **Complete:** `MaterialGraphHLSL` + `RHIBindless` (`kMaxMaterialGraphBindlessTexturesTier1/2=16`, dynamic `64 B`/`128 B` header packing across Forward bindless, VisBuffer DAG/Instanced, and VSM cutout), NRI D3D12 descriptor-table root-DWORD grouping in `ComputeAutoPipelineLayoutRootDwords`, `MaterialGraphRuntime` descriptor-range bypass for `9–16` texture bindless graphs, and `AssetLinter_MaterialGraph.cpp` (`M016` Warning); `KiteM53TextureBudget16Tests` (`1.58s` Rel / `3.68s` Dbg) & `_GPU` (`10.98s` Rel / `20.00s` Dbg, D3D12 & Vulkan `PSNR=100.00 dB`, `0` `[NRI Error]`, Rel VisBuffer `8-tex=8.749 ms` / `16-tex=7.970 ms` D3D12, `7.100 ms` / `6.923 ms` Vulkan), `KiteM53CapabilityProbeTests`, `KiteM53TextureSamplingTests`, `KiteM53TextureObjectsTests`, `KiteM53SchemaV2Tests`, `KiteM53BindlessHeapTests`, `KiteMaterialGraphNodesTests`, `KITE_ARCH_CHECK PASS`, and `test_m53.py` PASS. |
| [x] S07 | Custom HLSL node with typed pins, allowlisted includes, `KITE_SAMPLE` macros, `#line` mapping and `M014`. | **Complete:** `CarPaintFlake.hlsli` + modular `MaterialCustomHLSL.hpp/.cpp` (`CustomHLSL` node definition & lowering, lexer rejecting `register`/`cbuffer`/`tbuffer`/`Texture*`/`SamplerState`/`*Buffer`/`RW*`/`groupshared`/`numthreads`/`#pragma`/unallowlisted `#include` with exact `NodeID` & 1-based line, allowlisted `engine://Shaders/MaterialCustom/*.hlsli` content-hashed into `CompilerKey`, `KITE_SAMPLE`/`KITE_SAMPLE_LEVEL`/`KITE_SAMPLE_GRAD` macros across Forward `space1`/`space9` and VisBuffer Compute `SampleGrad`/`SampleLevel`, raw `.Sample(` Forward fallback via `MG_CUSTOM_HLSL_RAW_SAMPLE`, `#line` DXC `NodeID`+line/col mapping in `MaterialGraphProgram.cpp`, and Cooker `M014` Error in `AssetLinter_MaterialGraph.cpp`); `KiteM53CustomHLSLTests` (`2.74s` Rel / `5.21s` Dbg) & `_GPU` (`124.70s` Rel / `18.61s` Dbg, D3D12 & Vulkan `PSNR=100.00 dB`, raw `.Sample()` Forward fallback, `0` `[NRI Error]`), `KiteCookerLintTests` (`10.16s`), `KiteM53CapabilityProbeTests`, `KiteM53TextureBudget16Tests` & `_GPU`, `KiteM53TextureSamplingTests`, `KiteM53TextureObjectsTests`, `KiteM53SchemaV2Tests`, `KiteMaterialGraphNodesTests`, `KITE_ARCH_CHECK PASS`, and `test_m53.py` PASS. |
| [x] S08 | `QualitySwitch`, `ShadingPathSwitch`, `DDX`/`DDY` including the compute neighbor-difference path. | **Complete:** Modular `MaterialSwitchAndDerivatives.hpp/.cpp` + IR dead-branch pruning & texture-object resolution (`MaterialGraph.cpp`, `MaterialGraphTextureObjects.cpp`, `MaterialGraphHLSL.cpp`) + `VisMaterialEvaluate`/`VisBufferRasterCutoutGraph` attribute differentials + `RenderQualityPreset`/`MaterialQualityOverride` permutation routing (`SceneRenderSettings.hpp`, `CustomProgramCache`, `RHISceneRenderer`) + `PackVisMaterialEvalScalarParams` (`CustomMaterialProgram.hpp`, `MaterialGraphRuntime.cpp`, VisBuffer/VSM passes); `KiteM53SwitchesAndDerivativesTests` (`4.01s` Rel / `6.99s` Dbg) & `_GPU` (`16.76s` Rel / `36.60s` Dbg, all 5 quality presets across Forward & VisBuffer, Forward vs VisBuffer `ShadingPathSwitch`, analytic `DDX`/`DDY` parity `relErr=0.7704%` `meanAbsErr=0.0349%` D3D12 & `relErr=0.6556%` `meanAbsErr=0.0297%` Vulkan, compute cost Rel `5.87->5.72 ms` D3D12 / `4.79->4.73 ms` Vulkan with `derivNodes=2` `ancestorReEvals=30` and `0` compute-derivative overhead on baseline, `0` `[NRI Error]`), `KiteM53CustomHLSLTests_GPU` (`11.33s` Rel `PSNR=100.00 dB`), `KiteM53CapabilityProbeTests`, `KiteM53TextureBudget16Tests`, `KiteM53TextureSamplingTests`, `KiteM53TextureObjectsTests`, `KiteM53SchemaV2Tests`, `KiteMaterialGraphNodesTests`, `KITE_ARCH_CHECK PASS` (`1429` files, `0` violations), and `test_m53.py` (`6/6` OK). |
| S09 | `CustomizedUV0`–`3` and `PerInstanceCustomData` through a parallel `DeviceLocal` `space8` SSBO (dirty-range staging upload) and `MaterialCustomDataComponent`. | Custom UVs match per-pixel evaluation on linear fields in both routes. 1,000 instances with distinct data. `GPUInstanceData` remains 256 B. Save, reload and Play/Stop preserve values. |

### Wave 2 · Shade what makes it beautiful

| ID | Commit scope | Evidence required before merge |
|---|---|---|
| S10 | Sync C++ `VisibilityBufferData.hpp` with `VisGBufferCommon.hlsli` (`0..5`), extend to GBuffer meta v2 (5-bit model ID in bits 0–2 and 6–7), extract shared `ShadingModels.hlsli` from `SurfaceLightingCommon.hlsli`, and add character tile queue. | Legacy scenes produce identical GBuffer contents. Simple-PBR tiles stay within the 2% budget. Forward, deferred and ray-query paths include `ShadingModels.hlsli`. |
| S11 | Gate existing `DefaultLit` multiscatter energy compensation per `RenderQualityPreset`, extend compensation to `ClearCoat` (`ApplyClearcoatSplit`) and `RayTracingCommon`, and add `FromExpression` with a declared static model set. | White-furnace sweep within 0.97–1.0 for DefaultLit and ClearCoat. Toggle per quality preset. A graph switching two models per pixel classifies correctly. |
| S12 | `AssetKind::SubsurfaceProfile`, profile atlas, Burley diffusion in `SubsurfaceScatteringPass` (inline queue execution, zero new mid-frame D3D12 `AsyncCompute` submits or runtime `WaitIdle()`), dual-lobe skin specular, transmission, `M_Skin`, `M017`. | Step-lit slab bleed within 10% of the authored radius. Ear transmission responds to thickness. Pass within budget. Two profiles on one screen stay separate. |
| S13 | Eye model, `M_Eye`, `MF_EyeRefraction`. | Iris parallax and cornea refraction track a moving camera without swimming. Separate iris normal changes diffuse only. Hero eye capture on both backends. |
| S14 | Hair model (Marschner R, TT, TRT with dual-scattering approximation) for cards, `M_Hair`, ray-query simplification documented. | Lobe test against the CPU reference. Hair cards with TAA and VSM show no flicker in an orbit clip. Within budget. |
| S15 | Single Layer Water model and pass after opaque, shared optical math extracted from `WaterSurface.hlsl` into an Engine `.hlsli`, `M_SingleLayerWater`. | Depth-dependent absorption matches Beer-Lambert within 2% on a ramp pool. Refraction is stable at grazing angles. Zero dependency on `Plugins/Water`. |

### Wave 3 · Translucency and glass

| ID | Commit scope | Evidence required before merge |
|---|---|---|
| S16 | `Modulate`, `AlphaComposite`, `AlphaHoldout`, `SortPriority`, two-sided translucency. | Analytic blend fixtures per mode against expected formulas. Sort priority overrides distance. Legacy `Transparent` and `Additive` output unchanged. |
| S17 | `VolumetricNonDirectional` lighting and `RenderAfterDOF`. | Particle field cost against `SurfaceForward` at equal coverage. After-DOF content stays sharp with DOF enabled. |
| S18 | `ThinTranslucent` model and `M_ThinGlass`. | Colored transmittance and top specular in one pass. Bottle hero capture. Within 10% of an equivalent translucent material. |

**Decision after S18.** A shading-only release may skip to S28–S30 if Waves 4–5 are explicitly deferred. Publish the reduced scope and do not credit deferred items.

### Wave 4 · Material domains

| ID | Commit scope | Evidence required before merge |
|---|---|---|
| S19 | Custom depth and stencil target (lifetime declared for M54 transient aliasing safety; zero runtime `WaitIdle()`), `RenderCustomDepth` and stencil value on primitive components, Nanite through the indexed LOD path. | 50 tagged primitives within budget. Stencil values read back exactly. Untagged scenes allocate nothing. |
| S20 | Post-process domain with four locations (inline pass execution, zero new mid-frame D3D12 `AsyncCompute` submits), `SceneTexture` (lifetime-safe under M54 transient VRAM aliasing), `PostProcessVolumeComponent` blending, `M018`. | Outline from custom stencil, desaturation before bloom, and a replacing tonemapper. Extent correct under DRS. Unavailable inputs fail validation on the forward route. |
| S21 | Deferred decal domain executing full graphs in `DecalBufferPass`, output masks, sort priority, emissive. Fast path kept. | Animated tire-mark and grime decals. Masks leave unselected channels untouched. 100 decals within budget. Fast-path content unchanged. |
| S22 | Light function domain with a dynamic atlas sampled through the cookie path (zero new mid-frame D3D12 `AsyncCompute` submits or runtime `WaitIdle()`). | Window-projection on spot and directional lights, animated caustic on a point light. 8 animated functions within budget. VSM unchanged. |
| S23 | UI domain in `CanvasRenderer` with batching by material (zero `Engine/SceneRendering` dependency). | Animated health-bar material in the packaged Runtime HUD. Batch-break count and cost reported. |
| S24 | Volume domain with `LocalFogVolumeComponent` evaluated per froxel in existing `FroxelFogPass` (zero extra queue submits). | Noise-driven fog in a box volume with a `Texture3D`. Overlap cap enforced and counted. 4 volumes within budget. |

### Wave 5 · Tooling

| ID | Commit scope | Evidence required before merge |
|---|---|---|
| S25 | Usage flags, usage-driven cooking, runtime fallback, ledger enforcement, `M021` and `M019` (preserving M52 R23's `M013`). | Assigning to a new primitive kind sets the flag and dirties the asset. Missing usage draws the default material and logs once. Cooked permutation count drops against S03 for Sandbox. |
| S26 | `MaterialDebugViewMode` including shader complexity from M52 R19 reflection and forward quad overdraw. | Every mode on both backends. Complexity source labeled per backend. Unavailable counts show as unavailable. |
| S27 | Studio node search, subgraph copy and paste, find-in-graph, parameter groups and sort priority, pin hover preview, Material Analyzer, and decoupled/throttled Active Material Preview (removing the `+10 ms` Editor active-preview stall). | Exercise the actual UI: paste between two graphs, undo, save, reopen. Analyzer finds an injected duplicate parameter and an unused texture. Active preview throttling verified or manual GUI results labeled `NOT RUN`. |

### Wave 6 · Integration and release

| ID | Commit scope | Evidence required before merge |
|---|---|---|
| S28 | Hero gallery for all ten assets in [architecture §10](ARCHITECTURE.md#10-appearance-acceptance) across Studio, Scene and domain views on both backends, artist review log, optional matched UE5 captures. | Every gate in §10 passes or is recorded as blocked. UE5 comparisons without a reproducible setup are labeled unavailable. |
| S29 | Combined hero scene timing, 1,000-frame lifetime soak with create, edit and destroy cycles for every new domain. | §9 targets met on both backends. No memory growth, stale handles, validation errors or new PSOs after warm-up. |
| S30 | `ShaderPrewarmer::AuditM53MaterialShaders`, lint `M014`–`M021`, reachable export fixtures, legacy scene matrix, plugin materials, closure report. | Existing six `verify_runtime_export.py` cases plus one per new domain pass. Old scenes render unchanged. Each S ID links to a commit and artifact. |

## 3. Promotion checklist

- [ ] **Evidence** — Each result names revision, configuration, hardware, backend, sample count, capture IDs, metric, threshold and outcome.
- [ ] **Appearance** — Hero review and the objective checks in [architecture §10](ARCHITECTURE.md#10-appearance-acceptance) pass. Cross-backend agreement and UE5 comparison are reported separately.
- [ ] **Cost** — [Architecture §9](ARCHITECTURE.md#9-performance-budgets) passes against the S03 frozen values with identical settings.
- [ ] **Compatibility** — No forced asset rewrite, identical legacy GBuffer data, unchanged plugin sources, clean cooking and runtime export.
- [ ] **Decision** — Material quality, platform coverage and M50/M52 status are reported separately. Untested vendors and manual checks are `NOT RUN`.

**Out of scope.** Substrate multi-slab BSDFs, hair strands and groom simulation, general material runtime and streaming virtual texturing (M54 Terrain RVT remains terrain-specific), curve atlas parameters, a mobile or forward-only shading path, and heterogeneous volumes. Each needs its own proposal once a named asset requires it.
