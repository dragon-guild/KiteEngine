# Milestone 69 — Visual FX 3.0: Shadowed Volumetrics, Heat Distortion, MaterialGraph Performance & Fluids Architecture

- **Milestone:** `M69` (`Phase 98.0`–`98.4`)
- **Status:** Complete (`20/20` checkpoints — `5` Release Waves / `10` Batches `M69-A0`..`M69-E1` / `20` Atomic Checkpoints `M69-A0.1`..`M69-E1.2`, covering `20` Canonical Requirements `C69-01`..`C69-20`; **Waves 1–4 Shadowed Particles / Six-Point Lightmaps / Native Heat Distortion, Async MaterialGraph & Prepare Caching, Multi-Stage GPU Simulation & 2D Eulerian Fluids, Sparse 3D Volume (`KTDC VOLU`) Ray-Marched Smoke/Fire**, **Wave 5 `ControlRigGym` Showcase, D3D12/Vulkan Parity & Closure**).
- **Scorecard & Closure:** [`M69_VFX_3_0_SCORECARD.md`](../../reviews/M69_VFX_3_0_SCORECARD.md) · [`M69_CLOSURE_REPORT.md`](../../reviews/M69_CLOSURE_REPORT.md)
- **Plan:** [`PLAN.md`](PLAN.md)
- **Prerequisites:**
  - `M29E` ([`VFX Performance & Hardening`](../MILESTONE_29E_VFX_PERFORMANCE_AND_HARDENING/ARCHITECTURE.md) — GPU Radix Sort, `VFXCompileQueue`, lazy `ParticlePool`, `u_VFXExposedParams[16]`, `space3` clustered lighting)
  - `M36` / `M37` ([`Material System 2.0`](../MILESTONE_36_MATERIAL_SYSTEM_2_0/ARCHITECTURE.md) & [`Lighting & Atmosphere 2.0`](../MILESTONE_37_LIGHTING_AND_ATMOSPHERE_2_0/ARCHITECTURE.md) — `RenderFrameBlackboard`, Reversed-Z, `CloudShadowMap`, Froxel Fog, `VSM`)
  - `M39` ([`Visual FX 2.0`](../MILESTONE_39_VFX_SYSTEM_2_0/ARCHITECTURE.md) — `RGBA16F` Curve/Gradient LUT `VCRV`, `CurlNoise`, `ForceFields`, Reversed-Z Depth Collision, GPU Event Ring, `Half`/`Quarter`-Res Bilateral, Particle Lights, FlowMap flipbooks, `KTDC VFLD`, `Beam`/`Decal`, `AssetLinter` `V001`–`V004`)
  - `M46` / `M48` / `M49` (`PhysicalAtmosphere` `CloudShadowMap`, `WaterWakeMap` / water surface queries, `TerrainHeightfieldAtlas` / splat data interfaces)
  - `M53` / `M54` ([`Material Domains & Shading`](../MILESTONE_53_MATERIAL_EXPRESSION_DOMAINS_AND_SHADING/ARCHITECTURE.md) & [`Render/Material Perf Hardening`](../MILESTONE_54_RENDER_AND_MATERIAL_PERFORMANCE_HARDENING/ARCHITECTURE.md) — `MaterialUsageFlag::Particles`, `space9` bindless heap, `ShaderPrewarmer`)
  - Commit `63b069939` (`VFXMaterialBinding` thread-safe Graph resolve cache baseline in [`VFXMaterialBinding.cpp`](../../../Engine/SceneRendering/src/VFXMaterialBinding.cpp))

---

## 1. Motivation, UE5 Niagara Gap Audit & System Data Flow

Following **M29E** and **M39**, KiteEngine already covers roughly 65–75% of UE5 Niagara's core runtime stack (GPU Compute sim, Radix Sort, 5 output kinds, Reversed-Z depth collision, GPU Event Ring, `CurlNoise`/`ForceFields`/`VectorField`, Skinned surface emission, Particle Lights, FlowMap flipbooks, and Half/Quarter-Res Bilateral upsampling). Four high-impact production gaps remain between M39 and AAA explosive/atmospheric VFX parity:

1. **Flat Unshadowed Smoke & Missing Native Heat Distortion:** [`VFXParticleUber.hlsl`](../../../Engine/Resources/Shaders/VFXParticleUber.hlsl) (`VolumetricWrap` / `StandardPBR`) does not sample directional/local shadows (`CascadeShadowAtlas` / `LocalShadowAtlas` are already declared on RenderGraph in [`VFXTranslucentPass_Stages.cpp`](../../../Engine/SceneRendering/src/Passes/VFXTranslucentPass_Stages.cpp#L237-L242)) or `CloudShadowMap` (`t2, space5`), lacks **6-Point Directional Lightmap** shading for volumetric smoke/fire flipbooks, and has no native zero-graph-compile **Heat Distortion** path reusing `u_OpaqueSceneColor` (`t5, space2`).
2. **Synchronous MaterialGraph Compilation & Per-Frame Prepare Churn:** `RHISceneRenderer::SetAsyncMaterialGraphCompilation(bool)` in [`RHISceneRendererAccessors_PostAndPick.cpp`](../../../Engine/SceneRendering/src/RHISceneRendererAccessors_PostAndPick.cpp#L614) defaults to `false`, causing synchronous multi-second DXC hitches on first spawn when an effect binds a custom MaterialGraph. [`VFXTranslucentPass_Prepare.cpp`](../../../Engine/SceneRendering/src/Passes/VFXTranslucentPass_Prepare.cpp) rebuilds `SelectMaterialGraph`, `ResolveSurface`, and `GraphDescriptorPool` entries per frame instead of caching per `(MaterialPath, FrameSlot)`. Additionally, legacy `BurstCount > 0 && BurstInterval == 0` in [`ParticleSystem.cpp`](../../../Engine/VFX/src/ParticleSystem.cpp#L617) silently skips spawning instead of normalizing to a `t = 0` `Burst` block.
3. **No Multi-Stage GPU Simulation or Eulerian 2D Fluids:** [`VFXSimulationPass.hpp`](../../../Engine/SceneRendering/src/Passes/VFXSimulationPass.hpp) runs a single monolithic update dispatch without Niagara-style multi-stage passes (`GridHash -> Neighbor/Fluid -> Integrate`) or cross-system GPU Data Interfaces for M49 Terrain height/splat, M48 Water wakes, and M38 Skeletal bone velocities.
4. **No Sparse 3D Volume (`VDB`-Equivalent) Ray-Marched Smoke/Fire:** Billboard flipbooks parallax-pop under orbiting cameras during close-up explosions and fires. KiteEngine needs a lightweight cooked sparse 3D brick volume format (`KTDC VOLU` / `.kitevol`) and a half-resolution temporal ray-marched `HeterogeneousVolumePass` integrated with VSM, self-shadowing transmittance, blackbody fire emission, and FroxelFog.

```mermaid
flowchart TD
    DSL["VFX Asset DSL + Legacy Burst Auto-Normalizer + V005-V008 Lint"] --> BIND["VFXMaterialBinding Cache + Async MaterialGraph Prewarm"]
    SIM["VFXSimulationPass: Stage 0 GridHash -> Stage 1 Neighbor/Fluid2D -> Stage 2 Integrate"]
    DI["GPU Data Interfaces: M49 Terrain / M48 Water / M38 Skeletal BoneVel"] --> SIM
    VOLC["KiteCooker import-volume (KTDC VOLU / .kitevol Brick Atlas)"] --> HVP["HeterogeneousVolumePass (Half-Res Temporal Ray-March + Blackbody)"]
    BIND --> PREP["VFXTranslucentPass_Prepare (MaterialPath, FrameSlot Cache)"]
    SIM --> PREP
    PREP --> UBER["VFXParticleUber.hlsl (CSM/Cloud Shadow + SixPointLightmap + HeatDistortion)"]
    REFR["CopyRefraction (Auto-Triggered by HeatDistortion)"] --> UBER
    SHADOW["CascadeShadowAtlas + CloudShadowMap (t2, space5)"] --> UBER
    SHADOW --> HVP
    HVP --> COMP["Scene Composite + Reversed-Z Bilateral Upsample"]
    UBER --> COMP
```

### Non-Negotiable AI Implementation Invariants
1. **Root Signature Headroom (`<= 64` DWORDs):** Baseline `VFXParticleUber.hlsl` uses `17/64` DWORDs. New shadow, 6-point lightmap, and distortion bindings MUST stay strictly `<= 64` DWORDs by reusing existing descriptor spaces (`space1` `t0..t2`, `space2` `t5..t6`, `space5` `t0..t2`) and existing RenderGraph shadow declarations.
2. **TU Size Hygiene (`<= 1,000` Lines):** Every new or modified `.cpp`/`.hpp` TU under `Engine/VFX`, `Engine/SceneRendering`, and `Engine/Cooker` remains `<= 1,000` lines.
3. **Strict Subsystem Isolation:** `Engine/VFX` maintains **`0` RHI, `0` Physics, and `0` ImGui header leakage** (`python scripts/check_architecture.py` `0` violations).
4. **Zero Steady-State Heap Allocations:** Steady-state `VFXTranslucentPass_Prepare`, multi-stage simulation dispatch submission, and `HeterogeneousVolumePass` extraction execute with **`0` heap allocations** per frame (`TrackedTempAllocator` / fixed-capacity pools).
5. **ABI & Engine Contract Stability:** Preserves `KITE_SCRIPT_ABI_VERSION == 5` and `SDK::Version == 1`; all M69 asset formats remain backward-compatible with M39 `.kiteasset` emitters.
6. **Multi-Backend Parity:** D3D12 and Vulkan must achieve **`PSNR >= 40 dB`** across shadowed smoke, `SixPointLightmap`, `HeatDistortion`, `VFXFluid2DPass`, and `HeterogeneousVolumePass`, with `0` `[NRI Error]` messages under full validation.

---

## 2. Core Subsystems & Exact Data Contracts

### 2.1 Shadowed Volumetric Particles, `SixPointLightmap` & Native `HeatDistortion`
- **Directional & Cloud Shadowing (`VFXParticleUber.hlsl`):**
  - Samples existing RenderGraph `CascadeShadowAtlas` / `LocalShadowAtlas` (declared in [`VFXTranslucentPass_Stages.cpp`](../../../Engine/SceneRendering/src/Passes/VFXTranslucentPass_Stages.cpp#L237-L242)) and `CloudShadowMap` (`t2, space5`) inside `VolumetricWrap` and `StandardPBR` shading modes with soft PCF/radial-depth receiver offset to avoid harsh billboard self-shadowing banding.
  - Exposes per-emitter controls: `ReceiveShadows` (`bool = true`), `ShadowStrength` (`float = 0.85`), and `VolumetricSoftness` (`float = 1.0`).
- **6-Point Directional Lightmap (`ParticleShadingModel::SixPointLightmap`):**
  - Adds `SixPointLightmap` to `ParticleShadingModel` enum without altering existing enum indices.
  - Reuses `space1` texture slots with zero new root signature DWORDs: `t0` = Albedo/Alpha flipbook, `t1` = `+X/+Y/+Z` directional lightmap atlas (RGB packed), `t2` = `-X/-Y/-Z` directional lightmap atlas (RGB packed).
  - Evaluates per-pixel directional basis weights from the sun/primary light and dominant `space3` clustered point/spot lights against camera-basis tangent axes, producing crisp billowing self-lit smoke and fire explosions with real-time sun rotation parity.
- **Native Zero-Graph `HeatDistortion`:**
  - Adds native refraction/distortion mode in `VFXParticleUber.hlsl` driven by `u_ParticleNormalMap` (`t1, space1`) and `u_OpaqueSceneColor` (`t5, space2`), scaled by `DistortionStrength` and Reversed-Z soft-particle depth fade (`u_OpaqueSceneDepth`, `t6, space2`).
  - Automatically sets the scene `CopyRefraction` trigger in [`RHISceneRendererPasses_RouteAndTargets.cpp`](../../../Engine/SceneRendering/src/RHISceneRendererPasses_RouteAndTargets.cpp#L267-L270) whenever any visible emitter enables native distortion (`0` copy cost when no distortion emitters are visible).

### 2.2 Async MaterialGraph Default, Prepare Caching, DSL Auto-Normalization & Studio Presets
- **Async Compilation & VFX Prewarm:**
  - Flips `RHISceneRenderer::SetAsyncMaterialGraphCompilation(true)` ([`RHISceneRendererAccessors_PostAndPick.cpp`](../../../Engine/SceneRendering/src/RHISceneRendererAccessors_PostAndPick.cpp#L614)) to **default-on** (`false` retained for deterministic offline capture/test opt-out), displaying native `VFXParticleUber.hlsl` placeholder shading while a custom graph compiles asynchronously on `enkiTS`.
  - Prunes DXC shader variants for custom VFX graphs to **`MaterialUsageFlag::Particles` only** (M53), avoiding redundant VisBuffer/GBuffer/Decal/RayQuery permutations during VFX authoring and loading.
  - Extends `VFXMaterialBinding` cache (landed in `63b069939` in [`VFXMaterialBinding.cpp`](../../../Engine/SceneRendering/src/VFXMaterialBinding.cpp)) with boot-time prewarm hooks for scene-reachable VFX graphs.
- **Per-`(MaterialPath, FrameSlot)` Prepare Cache (`VFXTranslucentPass_Prepare.cpp`):**
  - Caches `ResolvedShaderSurface`, pipeline handles, and `GraphDescriptorPool` allocations keyed by `(MaterialPathHash, SourceGeneration, FrameSlot)` inside [`VFXTranslucentPass_Prepare.cpp`](../../../Engine/SceneRendering/src/Passes/VFXTranslucentPass_Prepare.cpp), eliminating redundant `SelectMaterialGraph`/`ResolveSurface` lookups and descriptor rebuilds.
  - Performance target: **`<= 0.15 ms/draw` CPU prepare time** in Release across `>= 16` concurrent emitters.
- **DSL Legacy Burst Auto-Normalization & `VFXStudioPanel` Presets:**
  - Fixes legacy `BurstCount > 0 && BurstInterval == 0` in [`ParticleSystem.cpp`](../../../Engine/VFX/src/ParticleSystem.cpp#L617) by automatically normalizing legacy fields into a single `t = 0.0` `Burst { time, minCount, maxCount, cycles: 1, interval: 0, probability: 1 }` block at load time (preserving explicit `Burst` lists unchanged) with a one-time deprecation diagnostic.
  - Emits clear diagnostics when `surfaceType` conflicts with `blendMode` (e.g., `Opaque` surface paired with `Additive` blend).
  - Adds 6 curated one-click authoring presets inside `Editor/UI/` `VFXStudioPanel`: **Muzzle Flash**, **Explosion**, **Fire & Smoke**, **Sparks**, **Shockwave**, and **Dust** — all authored on native `VFXParticleUber.hlsl` (`0` MaterialGraph compile hitches).

### 2.3 Multi-Stage GPU Simulation, `VFXNeighborGridCS`, `VFXFluid2DPass` & GPU Data Interfaces
- **Multi-Stage GPU Simulation Pipeline (`VFXSimulationPass.hpp`):**
  - Upgrades [`VFXSimulationPass.hpp`](../../../Engine/SceneRendering/src/Passes/VFXSimulationPass.hpp) from a single update pass to ordered **Simulation Stages**:
    - `Stage 0 — GridHash`: Builds fixed-cell spatial hash counts/offsets over active particles (`VFXNeighborGridCS.hlsl`).
    - `Stage 1 — Neighbor / Fluid`: Queries neighboring particles for separation/flocking/SPH-lite drag or advances Eulerian 2D velocity/density grids.
    - `Stage 2 — Integrate`: Integrates forces, Data Interface samples, curl noise, collision, and compact/radix-sort keys.
  - Preserves stage-batched barrier discipline (`<= 6` barriers total across all 3 stages) and zero CPU readback.
- **Eulerian 2D Fluid Solver (`VFXFluid2DPass`):**
  - Opt-in per-effect 2D semi-Lagrangian grid solver (`128x128` or `256x256` `RG16F`/`RGBA16F` ping-pong targets): impulse splat -> vorticity confinement -> Jacobi divergence projection -> advection.
  - Binds seamlessly as a GPU velocity/smoke/fire driver for ground blast dust, muzzle plumes, and rising flames while staying strictly optional (`0` VRAM when unused).
- **GPU Data Interfaces (Read-Only SRV Hooks):**
  - **Terrain DI (M49):** Samples `TerrainHeightfieldAtlas` + splat weights for ground-hugging smoke, tire dust tinting, and grass/mud burst colors.
  - **Water DI (M48):** Samples water surface height, flow velocity, and `WaterWakeMap` for foam/splash emitters and floating embers.
  - **Skeletal DI (M38):** Samples `ComputeDeformedArena` / `space6` bone transforms and finite-difference bone velocities for trailing sparks, cloth ash, and impact blood/oil bursts.

### 2.4 Sparse 3D Volume Sequences (`KTDC VOLU` / `.kitevol`) & `HeterogeneousVolumePass`
- **Cooked Sparse 3D Volume Format (`AssetKind::VolumeSequence`):**
  - New `KTDC` 4CC **`VOLU`** stored in `.kitevol` sidecars: `8x8x8` active brick indirection table + packed 3D brick atlas supporting **`R8_UNORM`**, **`BC4_UNORM`**, and **`R16_FLOAT`** density/temperature channels.
  - Headless importer: `KiteCooker import-volume <input_dir_or_vdb> --out <asset.kiteasset> --channel-format bc4|r8|fp16 --max-bricks <N>` (supports raw/slice/OpenVDB-optional ingestion, generating brick occupancy bitmasks and bounding boxes offline).
- **Half-Resolution Temporal Ray-Marched `HeterogeneousVolumePass`:**
  - Executes at half internal display resolution using `RenderFrameBlackboard` + Reversed-Z opaque depth termination (`KiteDepthCommon.hlsli`).
  - Features blue-noise ray start jitter, temporal reprojection with neighborhood clamping, directional VSM shadow lookup, multi-step **transmittance self-shadowing**, physically motivated **blackbody temperature-to-RGB emission** for fire cores, M37/M46 **FroxelFog** aerial perspective integration, and edge-aware Reversed-Z **Bilateral Upsample** matching M39's Half-Res particle path.

### 2.5 `AssetLinter` (`V005`–`V008`) & Headless CLI (`KiteCooker vfx-inspect`)
Extending M39's `V001`–`V004` lint family:
- **`V005` — Legacy Burst Ambiguity:** Flags `burstCount > 0` with `burstInterval == 0` and recommends explicit `Burst` blocks.
- **`V006` — MaterialGraph Usage/Blend Conflict:** Flags VFX graphs compiling unused non-`Particles` domains or conflicting `surfaceType` vs `blendMode` settings.
- **`V007` — Missing Six-Point Atlas Channel:** Flags `SixPointLightmap` emitters missing either `+XYZ` (`t1`) or `-XYZ` (`t2`) lightmap textures.
- **`V008` — Volume Sequence Budget Exceeded:** Flags `.kitevol` assets exceeding brick-atlas memory limits or missing precomputed occupancy bounds.
- **`KiteCooker vfx-inspect <asset.kiteasset>`:** Prints emitter shading model, burst timeline, GPU stage count, bound MaterialGraph usage flags, and `.kitevol` brick occupancy/VRAM footprint.
