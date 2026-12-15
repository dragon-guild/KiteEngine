# Unreal Engine Landscape & Auto-Material Porting Guide

> **Scope:** End-to-end, milestone-style workflow for porting an Unreal Engine `Landscape` + `LandscapeAutoMaterial` + `LandscapeGrassType` + Sky/Clouds/Fog map (for example `LandscapeAutoMaterial_Island_Example`) into KiteEngine's [`Samples/Sandbox`](../../Samples/Sandbox/Sandbox.kiteproj) project.
> **Related Guides:** [`ASSET_IMPORT_GUIDE.md`](ASSET_IMPORT_GUIDE.md) · [`MATERIAL_IMPORT_GUIDE.md`](MATERIAL_IMPORT_GUIDE.md) · [`MODEL_IMPORT_GUIDE.md`](MODEL_IMPORT_GUIDE.md) · [`MEDIA_IMPORT_GUIDE.md`](MEDIA_IMPORT_GUIDE.md) · [`OPEN_WORLD_GUIDE.md`](OPEN_WORLD_GUIDE.md) · [`Plugins/Terrain/README.md`](../../Plugins/Terrain/README.md) · [`Plugins/Foliage/README.md`](../../Plugins/Foliage/README.md) · [`Plugins/Water/README.md`](../../Plugins/Water/README.md)

---

## 1. Feasibility & 1:1 System Mapping

KiteEngine natively supports all core building blocks required to recreate a UE open-world island landscape inside `Samples/Sandbox` (`Sandbox.kiteproj` already enables `kite.terrain`, `kite.foliage`, and `kite.spline`; `kite.water` can be enabled optionally for surrounding ocean water). Because KiteEngine does not ingest `.umap`, `.uasset`, or UE Material Graph shaders directly, you export raw exchange assets from Unreal Editor and assemble them using KiteEngine's native systems.

| Unreal Engine Feature / Actor | KiteEngine Native Equivalent | Notes & Limits |
| :--- | :--- | :--- |
| **`Landscape`** | `kite.terrain/Terrain` ([`TerrainHeightmapIO.cpp`](../../Plugins/Terrain/Runtime/src/TerrainHeightmapIO.cpp)) | Imports **16-bit PNG** or **16-bit RAW** heightmaps up to `8192×8192`; supports `MeshLODOrNanite` and opt-in `GPUHeightfieldClipmap` (M49) + Terrain RVT (M54). |
| **`LandscapeAutoMaterial`** | **8-Layer PBR Material Editor** + **`Apply Auto-Splat Rules`** or **Splatmap RGBA8** | Supports up to **8 material layers** per terrain. Complex UE shader nodes (multi-band macro variation, custom triplanar graphs) are not auto-converted. |
| **`LandscapeGrassType`** (dense procedural grass) | `kite.foliage` **`IsProceduralOnly`** (`Procedural Ring Only`) | Streams procedural grass rings on `enkiTS` workers with zero disk footprint; filters by 8-channel `SplatLayerWeights`, slope, height, FBM clumping, `EnableNanite`, `NanitePreserveArea`, and `FoliageWindBend`. |
| **`DirectionalLight` + `SkyAtmosphere` + `SkyLight`** | **Physical Sky & Sun Rig** (`SkyboxComponent` `SkyboxType: 2` + `DirectionalLightComponent` `AtmosphereSunLight: true`) | Hillaire physical atmosphere + Dynamic Sky IBL synced with the sun (`Ctrl + L` viewport orbit). |
| **`VolumetricCloud`** | `VolumetricCloudComponent` | Temporal half-res volumetric clouds coupled to `GlobalWindComponent`. |
| **`ExponentialHeightFog`** | `VolumetricFogComponent` + `SkyboxComponent` Aerial Perspective | Distance haze across mountain ridges via `AerialPerspectiveDistanceKm` / `AerialPerspectiveIntensity` plus froxel volumetric fog near the ground. |
| **`PostProcessVolume` & `CineCameraActor`** | `CameraComponent` + `CameraPostProcessOverrides` | Reversed-Z depth (zero km-scale Z-fighting), AgX / ACES 2.0 tonemapping, AutoExposure, Bloom, 3D `.cube` LUTs. |
| **Static Rocks / Props** | `KiteCooker import-model --prefab` → `MeshInstance3D` | Imports `.fbx`, `.glb`, `.gltf`, `.obj` into `.kiteasset` meshes and wired prefabs. |
| **Surrounding Ocean** *(optional)* | `kite.water` ([`Plugins/Water/README.md`](../../Plugins/Water/README.md)) | Add `- kite.water` under `Plugins:` in `Sandbox.kiteproj`. |

### Critical Technical Caveats
1. **No direct `.umap`/`.uasset` import:** Export raw `.png`/`.r16`, `.fbx`/`.glb`, and PBR texture maps from Unreal Editor first.
2. **Maximum 8 terrain material layers:** Allocate your most visible surface layers (`Sand_Path`, `Grass`, `Dirt_Gravel`, `Cliff_Rock`, `Snow`, etc.) within 8 slots (Bank 0 = Layers `0..3`, Bank 1 = Layers `4..7`).
3. **Raw binary Splatmap format:** `ImportSplatmapRGBA8` in [`TerrainHeightmapIO.cpp`](../../Plugins/Terrain/Runtime/src/TerrainHeightmapIO.cpp#L189-L200) expects a **headerless raw interleaved RGBA8 binary** (`width × height × 4` bytes), **not** a compressed `.png` file. Heightmaps, by contrast, support both **16-bit PNG** and **16-bit RAW**.
4. **Coordinate system & unit conversion:** Unreal Engine uses **Z-up, centimeters** (`100 uu = 1 m`); KiteEngine uses **Y-up, meters** (`1 unit = 1 m`).

---

## 2. Execution Roadmap Overview

| Phase | Milestone Goal | Primary Tool | Exit Criterion | Status |
| :---: | :--- | :--- | :--- | :---: |
| **Phase 0** | Build `KiteCooker` & prepare staging folders | CMake / PowerShell | `KiteCooker.exe` & `KiteEditor.exe` ready; staging folders created | [ ] |
| **Phase 1** | Export raw heightmap, textures, meshes & optional weightmaps from UE | Unreal Editor | `16-bit` heightmap, PBR packs, `.fbx`/`.glb` grass, optional `.raw` splatmaps | [ ] |
| **Phase 2** | Ingest materials, models & terrain data into `Samples/Sandbox` | `KiteCooker` CLI | All `.kiteasset` files generated with `0` dry-run/lint errors | [ ] |
| **Phase 3** | Build Terrain grid, import heightmap & configure 8-layer materials | `KiteEditor` (`kite.terrain`) | Terrain matches UE proportions, layers blended, `.kiteterrain` saved | [ ] |
| **Phase 4** | Populate procedural grass & wind coupling | `KiteEditor` (`kite.foliage`) | Grass covers grass layer only, avoids sand path/cliffs, sways with wind | [ ] |
| **Phase 5** | Match sky, sun, clouds, fog, camera & props | `KiteEditor` (Scene/Lighting) | Atmosphere, haze, tonemapping, and composition match UE reference | [ ] |
| **Phase 6** | Profile GPU frame times & run project-wide lint | `ProfilerPanel` + `KiteCooker lint` | Smooth frame time, `0` lint errors (`T*`, `F*`, `L*`, `M*`), scene saved | [ ] |

---

## Phase 0 — Workspace & Tooling Preparation

### Checklist
- [ ] Build `KiteCooker` (Release) if not already present under `build/Tools/KiteCooker/Release/`.
- [ ] Verify `KiteEditor.exe` exists under `build/Editor/Release/KiteEditor.exe`.
- [ ] Create an external staging folder outside `Samples/Sandbox` for UE exports.
- [ ] *(Optional)* Enable `kite.water` in [`Samples/Sandbox/Sandbox.kiteproj`](../../Samples/Sandbox/Sandbox.kiteproj).

### Step 0.1 — Build `KiteCooker` (Release)
Run from the repository root (`d:\WorkSpace\SkiesStudio\KiteEngine`):
```powershell
python scripts/run_with_watchdog.py --inactivity-timeout 120 -- cmake --build build --config Release --target KiteCooker -j 8
```
Confirm `.\build\Tools\KiteCooker\Release\KiteCooker.exe` exists.

### Step 0.2 — Create External Staging Directory
Keep raw UE exports outside `Samples/Sandbox` (for example `D:\Temp\UE_Island_Export\`):
```text
D:\Temp\UE_Island_Export\
├── heightmap\          # Island_Height.png (16-bit) or Island_Height.r16
├── weightmaps\         # (Optional) Layer_Sand.png, Layer_Grass.png, ...
├── materials\
│   ├── M_Sand\         # BaseColor, Normal, Roughness/AO or ORM
│   ├── M_Grass\
│   ├── M_DirtGravel\
│   ├── M_CliffRock\
│   └── M_Snow\
└── foliage\
    ├── Grass_Short\    # .fbx/.glb + textures (Albedo with Alpha, Normal, Roughness)
    ├── Grass_Tall\
    └── Bush_Small\
```

### Step 0.3 — Optional Ocean Plugin (`kite.water`)
If your island needs surrounding ocean water, add `- kite.water` under `Plugins:` in [`Samples/Sandbox/Sandbox.kiteproj`](../../Samples/Sandbox/Sandbox.kiteproj).

---

## Phase 1 — Exporting Raw Assets from Unreal Engine

### Checklist
- [ ] Record UE `Landscape` Overall Resolution `(W × H)` and Transform `Scale X, Y, Z`.
- [ ] Export 16-bit grayscale PNG or `.r16` heightmap.
- [ ] Export PBR texture maps for 5–8 terrain layers and name them with KiteCooker slot tokens.
- [ ] Export `LandscapeGrassType` static meshes (`.fbx`/`.glb`) and ensure Albedo PNG alpha contains opacity mask.
- [ ] *(Optional)* Export grayscale weightmaps and pack into headerless raw RGBA8 `.raw` files.

### Step 1.1 — Record Landscape Dimensions & Unit Conversion
Select the **`Landscape`** actor in UE's Outliner and note:
- **Overall Resolution** `(W × H)` (for example `1009 × 1009`, `2017 × 2017`, `4033 × 4033`).
- **Transform Scale** `(Scale X, Scale Y, Scale Z)` (UE default is `100, 100, 100`).

Convert UE centimeters to KiteEngine meters:
- **Grid Spacing (m):**
  $$\text{Grid Spacing (m)} = \frac{\text{UE Scale X}}{100}$$
  *(e.g., `Scale X = 100` → `1.0 m`).*
- **Total Height Span (m)** *(UE 16-bit landscape spans `512 m` at `Scale Z = 100`)*:
  $$\text{Total Height Span (m)} = 512 \times \frac{\text{UE Scale Z}}{100}$$
  Set **`H Min (m) = 0`** and **`H Max (m) = Total Height Span`** (or `[-Span / 2, +Span / 2]` if centered around `Y = 0`).

### Step 1.2 — Export Heightmap
1. Open **Landscape Mode → Sculpt** (or **Import / Export** depending on UE5 version).
2. Under **Heightmap**, click **Export to File**.
3. Save as **16-bit grayscale `.png`** (recommended, dimensions auto-detected) or **`.r16`** (16-bit Little-Endian raw) at `D:\Temp\UE_Island_Export\heightmap\Island_Height.png`.

### Step 1.3 — Export Terrain PBR Texture Packs
In UE Content Browser, locate the textures used by `MWLandscapeAutoMaterial` (typically up to 5–8 primary layers: `[0] Sand_Path`, `[1] Grass`, `[2] Dirt_Gravel`, `[3] Cliff_Rock`, `[4] Snow`).
1. Right-click each texture → **Asset Actions → Export** as `.png` or `.tga` into `D:\Temp\UE_Island_Export\materials\M_<Layer>\`.
2. Name files using tokens recognized by [`MATERIAL_IMPORT_GUIDE.md`](MATERIAL_IMPORT_GUIDE.md):
   - Albedo: `*_BaseColor.png` or `*_B.png`
   - Normal: `*_Normal.png` or `*_N.png`
   - Packed ORM (`R=AO, G=Roughness, B=Metallic`): `*_ORM.png` (or separate `*_AO.png`, `*_Roughness.png`, `*_Metallic.png`)

### Step 1.4 — Export Foliage Meshes & Cutout Textures
1. Locate the `LandscapeGrassType` asset referenced by the UE landscape material and inspect its `Grass Varieties` (`StaticMesh`, density, scale range).
2. Right-click each `StaticMesh` → **Asset Actions → Export** to `.fbx` or `.glb` under `D:\Temp\UE_Island_Export\foliage\<Species>\`.
3. Export the leaf/blade textures. For **`Cutout`** alpha testing in KiteEngine, ensure the opacity mask is stored in the **Alpha channel** of the Albedo `.png` (`RGBA`).

### Step 1.5 — Optional: Pack UE Weightmaps into Raw RGBA8 Splatmaps
Skip this step if you prefer using KiteEngine's **Auto-Splat** + brush painting in Phase 3.

To preserve exact painted UE paths/layers:
1. Export each landscape target layer weightmap as a matching-resolution grayscale `.png` (e.g. `1024×1024` or `2048×2048`).
2. Pack up to 4 layers per bank (`Bank 0` = Layers `0..3`, optional `Bank 1` = Layers `4..7`) into a headerless raw RGBA8 binary file (`width × height × 4` bytes) using Python (`Pillow` + `numpy`):

```python
from PIL import Image
import numpy as np

# Bank 0: R = Layer 0 (Sand_Path), G = Layer 1 (Grass), B = Layer 2 (Dirt_Gravel), A = Layer 3 (Cliff_Rock)
paths = [
    r"D:\Temp\UE_Island_Export\weightmaps\Layer_Sand.png",
    r"D:\Temp\UE_Island_Export\weightmaps\Layer_Grass.png",
    r"D:\Temp\UE_Island_Export\weightmaps\Layer_DirtGravel.png",
    r"D:\Temp\UE_Island_Export\weightmaps\Layer_CliffRock.png",
]
imgs = [np.array(Image.open(p).convert("L"), dtype=np.float32) for p in paths]
stack = np.stack(imgs, axis=-1)  # (H, W, 4)

# Normalize each pixel so R + G + B + A == 255
sums = np.maximum(stack.sum(axis=-1, keepdims=True), 1e-5)
rgba = np.clip(np.round(stack / sums * 255.0), 0, 255).astype(np.uint8)

out_path = r"D:\WorkSpace\SkiesStudio\KiteEngine\Samples\Sandbox\Content\terrain\Island_Splat_Bank0.raw"
with open(out_path, "wb") as f:
    f.write(rgba.tobytes())
print("Saved raw RGBA8:", rgba.shape[1], "x", rgba.shape[0], "bytes =", rgba.nbytes)
```

---

## Phase 2 — Asset Ingestion into `Samples/Sandbox` via `KiteCooker`

> **Import Rules:** Always run `--dry-run --format json` first to verify discovered slots and `"status":"pass"`. Use `--max-res 2048` to align with the `Development` profile cap and avoid `LINT_OVERSIZED_TEXTURE_WILL_DOWNSCALE`. If UE DirectX (`Y-down`) normals look inverted in KiteEngine, re-import with `--flip-normal-y`.

### Checklist
- [ ] Dry-run and import all terrain layer PBR materials (`KiteCooker import-material`).
- [ ] Import foliage meshes (`KiteCooker import-model --no-split-submeshes`) and Cutout/Two-Sided materials (`M_Subsurface`).
- [ ] Import static rock/prop meshes with `--prefab`.
- [ ] Copy 16-bit heightmap (and optional `.raw` splatmaps) into `Samples/Sandbox/Content/terrain/`.

### Step 2.1 — Import Terrain Layer Materials
Repeat for each terrain layer (`Island_Sand`, `Island_Grass`, `Island_DirtGravel`, `Island_CliffRock`, `Island_Snow`):
```powershell
# 1) Dry-run validation
python scripts/run_with_watchdog.py --inactivity-timeout 120 -- .\build\Tools\KiteCooker\Release\KiteCooker.exe import-material `
  --project Samples\Sandbox\Sandbox.kiteproj `
  --source "D:\Temp\UE_Island_Export\materials\M_Grass" `
  --name Island_Grass --max-res 2048 --normal-convention auto --dry-run --format json

# 2) Live import after verifying JSON output
python scripts/run_with_watchdog.py --inactivity-timeout 120 -- .\build\Tools\KiteCooker\Release\KiteCooker.exe import-material `
  --project Samples\Sandbox\Sandbox.kiteproj `
  --source "D:\Temp\UE_Island_Export\materials\M_Grass" `
  --name Island_Grass --max-res 2048 --normal-convention auto --format json
```
This writes `Samples/Sandbox/Content/materials/Island_<Name>.kiteasset` and textures under `Samples/Sandbox/Content/textures/Island_<Name>/`.

### Step 2.2 — Import Foliage Meshes & Materials
1. **Import each grass/shrub mesh** (`--no-split-submeshes` keeps each species as one mesh asset for GPU instancing):
   ```powershell
   python scripts/run_with_watchdog.py --inactivity-timeout 120 -- .\build\Tools\KiteCooker\Release\KiteCooker.exe import-model `
     --project Samples\Sandbox\Sandbox.kiteproj `
     --source "D:\Temp\UE_Island_Export\foliage\Grass_Short\SM_Grass_Short.fbx" `
     --name Foliage_Grass_Short --no-split-submeshes --max-res 1024 --format json
   ```
2. **Create a Cutout + Two-Sided + Subsurface foliage material:**
   ```powershell
   python scripts/run_with_watchdog.py --inactivity-timeout 120 -- .\build\Tools\KiteCooker\Release\KiteCooker.exe import-material `
     --project Samples\Sandbox\Sandbox.kiteproj `
     --source "D:\Temp\UE_Island_Export\foliage\Grass_Short" `
     --name Mat_Foliage_Grass_Short `
     --parent builtin://materials/M_Subsurface `
     --surface Cutout --cull None --alpha-cutoff 0.45 --max-res 1024 --format json
   ```
3. **Import standalone static props/rocks** (add `--prefab` so `MeshInstance3D` + `MaterialComponent` are wired automatically):
   ```powershell
   python scripts/run_with_watchdog.py --inactivity-timeout 120 -- .\build\Tools\KiteCooker\Release\KiteCooker.exe import-model `
     --project Samples\Sandbox\Sandbox.kiteproj `
     --source "D:\Temp\UE_Island_Export\props\SM_Boulder.fbx" `
     --name Island_Boulder --max-res 2048 --prefab --format json
   ```

### Step 2.3 — Stage & Import Heightmap (`KiteCooker import-terrain` or Copy to `Content/terrain/`)
1. You can **either import headlessly directly into a cooked `.kiteterrain` + `.kitescene`**, or copy the heightmap for interactive import inside `KiteEditor`:
   ```powershell
   # Optional: copy raw 16-bit heightmap without resampling (never pass --max-res on 16-bit PNG heightmaps!)
   python scripts/run_with_watchdog.py --inactivity-timeout 120 -- .\build\Tools\KiteCooker\Release\KiteCooker.exe import-media `
     --project Samples\Sandbox\Sandbox.kiteproj `
     --source "D:\WorkSpace\SkiesStudio\Assets\UE_Island_Export\heightmap\Island_Height.png" `
     --output terrain/Island_Height.png --engine-plugins Plugins --format json

   # Recommended: generate 5-layer biome Auto-Splat .kiteterrain + Ocean + Sky .kitescene headlessly
   python scripts/run_with_watchdog.py --inactivity-timeout 120 -- .\build\Tools\KiteCooker\Release\KiteCooker.exe import-terrain `
     --project Samples\Sandbox\Sandbox.kiteproj `
     --source "D:\WorkSpace\SkiesStudio\Assets\UE_Island_Export\heightmap\Island_Height.png" `
     --name Island_Map --chunk-size 33 --splat-res 64 --spacing 1.0 --min-height 0 --max-height 220 `
     --biome island --layer-tex "1:textures/Grass_Wild/Grass_pe1jvwp0_4K_BaseColor.png,textures/Grass_Wild/Grass_pe1jvwp0_4K_Normal.png,textures/Terrain/ORM_Grass_Wild.png" `
     --clipmap --scene scenes/Island_Map.kitescene --create-scene --replace --add-sky --add-ocean --sea-level 0.90 `
     --pos -1008,0,-1008 --engine-plugins Plugins --format json
   ```
   - Supports **16-bit grayscale PNG** (`--source *.png`) and **headerless RAW16/R16** (`--source *.r16 --width 2017 --depth 2017 [--raw-be]`).
   - Built-in `--biome island` (plus `--auto-splat`, `--layer-mat <idx>:<vfs>`, `--layer-tex <idx>:<alb>[,<nrm>[,<orm>]]`, `--layer-tiling <idx>:<f>`, `--layer-color <idx>:<r,g,b>`, and `--add-ocean --sea-level <m>`) automatically bakes 5-layer height/slope splats (`Sand`, `Grass`, `Dirt_Moss`, `Cliff_Rock`, `Snow`) and spawns surrounding ocean water (`kite.water/Ocean`).
   - Optional pre-packed splat banks from Step 1.5 can be passed directly: `--splat0 terrain/Island_Splat_Bank0.raw [--splat1 ...] --splat-width 1024 --splat-height 1024`.
   - **Warning:** Do **not** pass `--max-res` on a 16-bit PNG heightmap in `import-media`, because `--max-res` converts images to 8-bit PNG and would cause severe terrain stair-stepping.
- If you generated `Island_Splat_Bank0.raw` (and `Bank1`) in Step 1.5 and prefer Editor-only assembly, keep them in `Samples\Sandbox\Content\terrain\`.

---

## Phase 3 — Terrain & 8-Layer Material Assembly in `KiteEditor`

Launch `KiteEditor`:
```powershell
.\build\Editor\Release\KiteEditor.exe
```
Open [`Samples/Sandbox/Sandbox.kiteproj`](../../Samples/Sandbox/Sandbox.kiteproj).

### Checklist
- [ ] Create `Samples/Sandbox/Content/scenes/Island_Map.kitescene`.
- [ ] Create Terrain entity and configure grid dimensions via **`Wz`**.
- [ ] Import heightmap (`PNG16` or `RAW16`) and enable **`GPU Heightfield Clipmap Mode`** (recommended for large maps) in **`Wd`**.
- [ ] Assign up to 8 `.kiteasset` materials in **`Mt`** and populate splats via **`Apply Auto-Splat Rules`** + **`Pt`** brush or **`Import Splat RGBA8`**.
- [ ] Save binary terrain data via **`Save KTDC Terrain`**.

### Step 3.1 — Create Scene & Terrain Grid
1. In **Content Browser**, navigate to `Content/scenes/`, right-click → **New Scene**, name it `Island_Map.kitescene`, and open it.
2. On the **Activity Rail**, activate **Terrain** mode (`kite.terrain`).
3. If no terrain entity exists, click **`+` (`Create Terrain Entity`)** on the left toolbar.
4. Select the Terrain entity and open **`Wz` (Terrain Creation & Infinite Grid Wizard)**:
   - **`Resolution Preset`**: select the size closest to your UE landscape (e.g. `1025 x 1025`, `2049 x 2049`, `4097 x 4097`). Note that **`Import PNG16 Heightmap`** automatically resizes `Width × Depth` to match your PNG dimensions (for example `2017 × 2017`).
   - **`Chunk Size`**: `33 (32 quads)` divides `2017` cleanly (`2016 / 32 = 63` square chunks); use `65 (64 quads)` for `2049`/`4097` or to keep chunk counts lower.
   - **`Splat Res`**: `64 px/chunk` (or `128 px/chunk` for sharp path transitions).
   - **`Wizard Spacing (m)`**: `UE_Scale_X / 100` (usually `1.0`).
   - **`Enable Multi-Tile Streaming`**: keep **unchecked** while importing PNG16/RAW16 heightmaps and authoring splats; enable streaming only after saving `.kiteterrain` if you need disk-paged chunk streaming.
   - Click **`Rebuild / Apply Grid`**.

### Step 3.2 — Import Heightmap & Select GPU Clipmap Mode
Open **`Wd` (World, I/O, Erosion & Overlays)** on the left toolbar:
1. Under **`Heightmap & Splatmap I/O`**:
   - **`Heightmap Path`**: enter `terrain/Island_Height.png` (relative to `Content/`).
   - **`H Min (m)`**: `0.0` (or `-Span/2`), **`H Max (m)`**: `Total Height Span` from Step 1.1.
   - Click **`Import PNG16 Heightmap`**. *(If using `.r16`, enter `RAW Width`, `RAW Depth`, leave `RAW16 Big Endian` unchecked for UE exports, and click **`Import RAW16`**).*
2. Under **`GPU Clipmap & Real-Time Deform (M49)`**:
   - Check **`GPU Heightfield Clipmap Mode`** for islands `>= 2 km × 2 km` to render full-range LODs at high FPS with compact memory usage.
3. Set **`KTDC Save Path`** to `terrain/Island_Map.kiteterrain` and click **`Save KTDC Terrain`**.

### Step 3.3 — Configure 8-Layer Materials & Blending
Open **`Mt` (8-Layer PBR Materials & Auto-Splat)**:
1. Set **`Material Layers`** (e.g. `5`).
2. Select each index in **`Edit Layer`** (`[0]`..`[4]`) and drop the corresponding `materials/Island_<Name>.kiteasset` into **`Material (.kiteasset)`** (auto-populates Albedo, Normal, ORM, and packs `_ORM.png` when needed).
3. Configure **`Tiling Scale`**, **`Slope Min/Max (deg)`**, and **`Height Min/Max (m)`** (toggle **`Overlay: Slope Heatmap`** in `Wd` to preview slopes visually):

| Layer | Suggested Name | `Tiling Scale` | `Slope Min – Max (deg)` | `Height Min – Max (m)` | Purpose |
| :---: | :--- | :---: | :---: | :---: | :--- |
| **`0`** | `Sand_Path` | `0.25` | `0 – 15` | `0 – 15` | Low ground & painted sandy path |
| **`1`** | `Grass` | `0.25` | `0 – 26` | `10 – 180` | Plains & gentle hills |
| **`2`** | `Dirt_Gravel` | `0.30` | `20 – 38` | `0 – 220` | Slope transition & path borders |
| **`3`** | `Cliff_Rock` | `0.15` | `32 – 90` | `0 – 500` | Steep cliffs & ridges |
| **`4`** | `Snow` | `0.20` | `0 – 45` | `220 – 600` | High mountain peaks |

*(Adjust `Height Min/Max` to match your imported elevation span.)*

4. Choose one of two splat population paths:
   - **Path A (Auto-Splat + Manual Path Paint):** Click **`Apply Auto-Splat Rules`**. Then select the **`Pt` (Paint surface splat layer)** brush, set `Layer = 0` (`Sand_Path`) on the bottom bar (`[` / `]` adjusts brush radius), and paint the winding sandy path across the valley.
   - **Path B (UE Raw Splatmap Import):** Open **`Wd` → `Heightmap & Splatmap I/O`**, set **`Splatmap Path`** = `terrain/Island_Splat_Bank0.raw`, enter exact **`Splat W`** and **`Splat H`**, and click **`Import Splat RGBA8`** (check `Splat Bank 1 (Layers 4-7)` when importing a second bank).
5. Click **`Save KTDC Terrain`** in `Wd` again to persist the splat weights.

---

## Phase 4 — Procedural Grass & Vegetation (`kite.foliage` — Foliage 2.0)

### Checklist
- [ ] Create a Foliage Volume entity (`DataPath = foliage/Island_Foliage.kitefoliage`) with streaming enabled.
- [ ] Add species (`Grass_Short`, `Grass_Tall`, `Bush_Small`) in **Species Studio**.
- [ ] Enable **`Procedural Ring Only`** (`IsProceduralOnly`) and configure **`8-Layer Splat Mask Weights`** so grass only spawns on `Grass` (and lightly on `Dirt_Gravel`), avoiding `Sand_Path` and `Cliff_Rock`.
- [ ] Enable **`Shadow Policy = NearOnly`**, **`Enable Nanite`**, and **`Preserve Foliage Area`**.
- [ ] Add a `GlobalWindComponent` entity for wind sway (`FoliageWindBend`).

### Step 4.1 — Create Foliage Volume & Species
1. Switch to **Foliage** mode (`kite.foliage`) on the **Activity Rail** and open **Species Studio** on the right dock.
2. Create or select the Foliage Volume entity: set **`DataPath (.kitefoliage)`** = `foliage/Island_Foliage.kitefoliage`, and enable **`Volume Visible`** + **`Enable Streaming`**.
3. Under the **Species** tab, click **`+ Add Species`** for each grass/shrub type.

### Step 4.2 — Per-Species Settings Reference
Configure each species in **Species Studio** ([`FoliageSpeciesPalettePanel.cpp`](../../Plugins/Foliage/Editor/src/FoliageSpeciesPalettePanel.cpp)):
- **`Identity & Rendering`**:
  - `Material`: `materials/Mat_Foliage_Grass_Short.kiteasset`
  - `Shadow Policy`: **`NearOnly`** *(keeps close grass shadowed while skipping distant VSM cascades)*
- **`LOD Meshes (0..3)`**:
  - `LOD Count`: `1` (or `2+` if additional LOD meshes were exported)
  - `LOD0 Mesh`: `models/Foliage_Grass_Short.kiteasset`
- **`Placement & Fit Rules`**:
  - `Min Spacing (m)`: `0.35 – 0.6` (short grass), `1.2 – 2.5` (shrubs)
  - `Density (/sqm)`: `2.0 – 8.0` *(must remain `<= 64 / sqm` to pass lint rule `F005`)*
  - `Min Slope (deg)` / `Max Slope (deg)`: `0` – `30`
  - `Min Height (m)` / `Max Height (m)`: match the grassy elevation range
  - `Min Scale` / `Max Scale`: `0.75` – `1.35`; `Align To Normal`: `0.4 – 0.7`
- **`8-Layer Splat Mask Weights`** *(controls path & cliff exclusion)*:
  - `Splat Layer 0` (`Sand_Path`): **`0.0`**
  - `Splat Layer 1` (`Grass`): **`1.0`**
  - `Splat Layer 2` (`Dirt_Gravel`): **`0.15`**
  - `Splat Layer 3` (`Cliff_Rock`) & `Splat Layer 4` (`Snow`): **`0.0`**
- **`Procedural 2.0, Clumping & Culling`**:
  - Check **`Procedural Ring Only`** (`IsProceduralOnly = true`)
  - `Procedural Ring (m)`: **`80 – 120`** *(must remain `<= 160 m` for lint rule `F005`)*
  - `Cull Distance (m)`: **`120`**
  - `ScaleToZeroStart (m)`: **`85`**, `Dither Width (m)`: **`10`**
  - `Noise Clump Scale`: `0.08`, `Noise Clump Strength`: `0.45`
- **`Nanite Virtualized Geometry`**:
  - Check **`Enable Nanite`** and **`Preserve Foliage Area`** (`Preserve Area Scale = 1.0 – 1.2`)

### Step 4.3 — Add Global Wind
Right-click **Scene Hierarchy** → create an empty entity named `Global Wind` → **Add Component → `GlobalWindComponent`** (set gentle breeze direction and speed `2.0 – 4.0 m/s`).

---

## Phase 5 — Atmosphere, Lighting, Clouds, Fog & Post-Process

### Checklist
- [ ] Create **Physical Sky & Sun Rig** and align sun direction (`Ctrl + L`).
- [ ] Add `VolumetricCloudComponent` for distant horizon clouds.
- [ ] Tune Aerial Perspective & add `VolumetricFogComponent` for distance haze.
- [ ] Add `CameraComponent` with AgX / ACES 2.0 tonemapping and place rock/prop prefabs.

### Step 5.1 — Sky, Sun, Clouds & Haze
1. **Sky & Sun:** Right-click empty space in **Scene Hierarchy** → **Create → Environment → Physical Sky & Sun Rig**. Hold **`Ctrl + L`** and drag in the Viewport to set sun elevation (`~35°–50°`) and azimuth to match the UE reference lighting.
2. **Volumetric Clouds:** Create entity `Volumetric Clouds` → **Add Component → `VolumetricCloudComponent`** and adjust cloud coverage/altitude for sparse cumulus bands near the horizon.
3. **Aerial Perspective & Fog:** On `SkyboxComponent`, tune `AerialPerspectiveDistanceKm` (`16 – 32 km`) and `AerialPerspectiveIntensity` (`1.0 – 1.4`) to tint distant mountain ranges atmospherically. Optionally add an entity with `VolumetricFogComponent` for subtle valley haze.
4. **Camera & Post-Process:** Create a **`Camera`** entity positioned along the sandy path looking toward the mountain range (FOV `50°–60°`, far clip `>= 10000 m`), and enable **AgX** or **ACES 2.0** tonemapping + calibrated Exposure.
5. **Props:** Drag imported boulder/rock prefabs from `Content/prefabs/` along the path edges.

---

## Phase 6 — Profiling, Linting & Sign-Off

### Checklist
- [ ] Save scene (`Ctrl + S`) and confirm **`Save KTDC Terrain`** was clicked after final terrain edits.
- [ ] Inspect **`ProfilerPanel`** GPU pass timings (`TerrainClipmap`, `TerrainRVTBake`, `VisBuffer`, `VolumetricCloudPass`, `VSM`).
- [ ] Run `KiteCooker lint` and verify `0` errors across all rule families.

### Step 6.1 — Run `KiteCooker lint`
Execute from the repository root:
```powershell
python scripts/run_with_watchdog.py --inactivity-timeout 120 -- .\build\Tools\KiteCooker\Release\KiteCooker.exe lint `
  --project Samples\Sandbox\Sandbox.kiteproj `
  --engine-plugins Plugins
```
Verify zero errors across:
- **`T001–T008`**: Terrain dimensions, clipmap bounds, `TERR` pages, and shader prewarm rules
- **`F001–F007`**: Foliage mesh/material refs, `ProceduralRingRadius <= 160 m`, `Density <= 64 / sqm`, valid `SplatLayerWeights`
- **`L001–L006`**: Atmosphere & lighting configuration
- **`M001–M004`**: Material graphs, instances, and texture resolution caps

---

## 3. Troubleshooting Quick Reference

| Symptom | Likely Cause | Fix |
| :--- | :--- | :--- |
| Terrain appears overly flat or excessively spiky | Incorrect `H Max (m)` conversion from UE `Scale Z` | Recompute `Span = 512 × (UE_Scale_Z / 100)` and re-import PNG16/RAW16 with exact `H Min` / `H Max` |
| `Import Splat RGBA8` fails or produces no change | Pointed to a `.png` instead of headerless raw RGBA8 bytes | Use the Step 1.5 Python script to write a `.raw` file of exact size `W × H × 4` bytes |
| Grass spawns across the sandy path | `Splat Layer 0` weight is still non-zero on the foliage species | In **Species Studio → 8-Layer Splat Mask Weights**, set `Splat Layer 0 = 0.0` and keep `1.0` on `Grass` |
| Terrain or rock normal maps look lit upside down | UE exported DirectX (`Y-down`) normal maps | Re-run `KiteCooker import-material` with `--flip-normal-y` |
| Distant grass pops out abruptly | `ScaleToZeroStart` is too close to `Cull Distance` | Set `ScaleToZeroStart ≈ 0.7 × Cull Distance` and `Dither Width = 8–12 m` |
