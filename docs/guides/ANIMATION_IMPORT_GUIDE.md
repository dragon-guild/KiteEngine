# KiteEngine Skeletal & Animation Import Guide

> **Scope:** Importing skinned characters (`Skeleton`, `SkeletalMesh`, `.skelgeom`, LODs, starter `AnimatorController`) and meshless motion takes (`AnimationClip`, target `Skeleton` binding) from `.fbx`, `.gltf`, and `.glb` sources via `AnimationImporter` / `KiteCooker import-animation`.
> **Router:** See [`ASSET_IMPORT_GUIDE.md`](ASSET_IMPORT_GUIDE.md) for static 3D models (`import-model`), PBR materials (`import-material`), and media (`import-media`).
> **Runtime & Authoring:** See [`ANIMATION_GUIDE.md`](ANIMATION_GUIDE.md) for `AnimatorController`/Pose Graph DSL, Linked Layers, Montages, Motion Matching, Motion Warping, ECS components, and C++/`ScriptableEntity` APIs.

---

## 1. AI Fast Path

1. **Dry-run first to inspect rig metadata** (`--dry-run --format json`): `SkeletalMeshImporter::ProbeSource` reports `boneCount`, `submeshCount`, `clipCount`, and resolved mode (`character` vs. `motion`) without writing files.
2. **Single-skin constraint on `.gltf`/`.glb`:** `GltfSkeletalImporter` requires a single unified skin per file (`"Multi-skin glTF requires an explicit selection"` if multiple separate skins exist — use unified exports such as `Soldier_Unified.glb`).
3. **Never convert rigged characters with `import-model`.** Static mesh import strips skinning weights and bones; always use `import-animation`.
4. **Adding additional motion takes later:** Pass `--mode motion --skeleton characters/<Char>/<Char>_Skeleton.kiteasset` so new animation clips validate against and bind directly to your existing rig without duplicating Skeleton assets.

---

## 2. Quick CLI Workflows (`KiteCooker import-animation`)

### Probe Character or Animation Source (`--dry-run --format json`)
```powershell
python scripts/run_with_watchdog.py --inactivity-timeout 120 -- .\build\Tools\KiteCooker\Release\KiteCooker.exe import-animation `
  --project Samples\AnimationDemo\AnimationDemo.kiteproj `
  --source Tests\Fixtures\Soldier_Unified.glb `
  --dry-run --format json
```

### Import Skinned Character + Starter Controller
```powershell
python scripts/run_with_watchdog.py --inactivity-timeout 120 -- .\build\Tools\KiteCooker\Release\KiteCooker.exe import-animation `
  --project MyGame\MyGame.kiteproj `
  --source "D:\Characters\Hero.fbx" `
  --name Hero --starter-controller --format json
```
Outputs under `characters/Hero/`:
- `Hero_Skeleton.kiteasset` (`AssetKind::Skeleton`)
- `Hero.skelgeom` (cooked skeletal vertex/bone geometry)
- `Hero_Mesh.kiteasset` (`AssetKind::SkeletalMesh`)
- `<TakeName>.kiteasset` (`AssetKind::AnimationClip` takes unless `--no-clips`)
- `Hero_Controller.kiteasset` (`AssetKind::AnimatorController` when `--starter-controller` set)

### Import Meshless Animation Clips Bound to an Existing Skeleton
```powershell
python scripts/run_with_watchdog.py --inactivity-timeout 120 -- .\build\Tools\KiteCooker\Release\KiteCooker.exe import-animation `
  --project MyGame\MyGame.kiteproj `
  --source "D:\Mocap\Sprint.fbx" `
  --mode motion --name Hero_Sprint `
  --skeleton characters/Hero/Hero_Skeleton.kiteasset
```

---

## 3. CLI Options Reference (`import-animation`)

| Option | Purpose | Default |
| :--- | :--- | :--- |
| `--project <path.kiteproj>` | Target project file (**required**) | — |
| `--source <file_or_dir>` | `.fbx`/`.gltf`/`.glb` file or folder (**required**) | — |
| `--selector <filter>` / `--model <filter>` | Filename/path substring filter when `--source` is a folder | Best-scoring `.fbx`/`.glb`/`.gltf` |
| `--name <identifier>` | Base name for Skeleton, Mesh, and folder | Sanitized source stem |
| `--mode <auto\|character\|motion>` | `auto` picks `character` when skinned mesh exists, else `motion` | `auto` |
| `--output-dir <relDir>` | Output directory relative to `AssetDirectory` | `characters/<Name>` or `animations/<Name>` |
| `--skeleton <skel.kiteasset>` | Existing target `Skeleton` `.kiteasset` inside `AssetDirectory` (motion mode) | Export source `Skeleton` for retargeting |
| `--no-clips` | Skip clip extraction in character mode | Import clips |
| `--starter-controller` | Generate starter `AnimatorController` `.kiteasset` | Disabled |
| `--no-lods` | Skip skeletal LOD generation | Generate LODs |
| `--engine-plugins <dir>` / `--no-lint` | Post-import `AssetLinter` (`A001`–`A004`) settings | Lint enabled |
| `--dry-run` / `--format <text\|json>` | Probe & preview JSON (`schemaVersion: 1`, `importer: "animation"`) | Execute + `text` |

---

## 4. KiteEditor Interactive Parity

1. Right-click in **Content Browser** -> **Import External Asset -> Character / Animation (.fbx / .glb / .gltf)...**, or drag-drop `.fbx`/`.gltf`/`.glb` onto KiteEditor.
2. Choose **Skinned Character (.kiteasset + .skelgeom)** or **Meshless Motion (.kiteasset Clips)** (optionally attach to an existing Skeleton via dropdown or drag-drop).
3. Both Editor modal and CLI route through `Kite::SkeletalMeshImporter`.

---

## 5. AnimationClip `.animbin` Sidecar Format & Headless/AI Editing

To keep projects lightweight and readable (25x–35x smaller than inline ASCII keyframes, and matching `SkeletalMesh`'s `.kiteasset` + `.skelgeom` pattern), `AnimationClip` splits storage into two files:

| File | Format | Contents | How to Edit |
| :--- | :--- | :--- | :--- |
| `<Clip>.kiteasset` | Lean text (~2–5 KB, ~50–150 lines) | `id`, `name`, `skeletonRef`, `signature`, `channelDataRef`, `duration`, `frameRate`, `Event` (notifies), `SyncMarker`, `MotionWarpWindow`, `RootMotion`, `FloatCurve`, `RetargetProvenance` | **Edit directly as text** (no CLI or Editor required) |
| `<Clip>.animbin` | Lossless binary (`KABN` v1, float32 + optional LZ4) | Bone `Channel` keyframes (`PosKey`, `RotKey`, `ScaleKey`, plus `CubicSpline` tangents when present) | Use `KiteCooker anim-inspect` / `anim-unpack` / `anim-pack`, `Animation Studio`, or FBX re-import |

### Key Guarantees
- **Bit-exact lossless round-trip:** `.animbin` stores full IEEE-754 `float32` timestamps, values, quaternions, and tangents (with lossless LZ4 compression). Repeated `unpack -> edit -> pack` cycles never accumulate quantization drift. Runtime lossy quantized clips remain isolated in `Intermediate/AnimCache/*.ktdc`.
- **Backward compatible:** Legacy `.kiteasset` clips with inline `Channel { ... }` blocks continue to load unchanged. If a clip has both `channelDataRef` and inline `Channel { ... }` blocks, inline blocks override matching bone names during load.
- **Metadata preservation on re-import:** Re-importing an FBX over an existing clip updates `.animbin` and preserves `id`, `Event`, `SyncMarker`, `MotionWarpWindow`, `RootMotion`, and `FloatCurve` from `.kiteasset`.
- **Automatic cache invalidation:** Both RAM `AnimationResourceCache` and disk `Intermediate/AnimCache/*.ktdc` (plus `ProjectCooker` `DerivedCacheStore`) hash both `.kiteasset` and `.animbin`, so edits take effect immediately.
- **Cooked packaging:** `ProjectCooker` skips raw `.animbin` files when packing `Data.kitepak` because cooked runtime clips are self-contained `KTDC ANIM` payloads.

### AI & Headless Editing Recipes (`KiteCooker anim-*`)

> **Tip:** `--project` is optional — `KiteCooker` automatically walks upward to find the nearest `*.kiteproj` or `Content/` directory. Always wrap commands with `python scripts/run_with_watchdog.py --inactivity-timeout 120 -- ...`.

#### 1. Inspect clip metadata & specific bone keyframes (`anim-inspect`)
```powershell
# Summary + bone list (text)
python scripts/run_with_watchdog.py --inactivity-timeout 120 -- .\build\Tools\KiteCooker\Release\KiteCooker.exe anim-inspect `
  Samples\LyraAniGym\Content\characters\Lyra_Manny\clips\MM_Unarmed_Walk_Fwd_Stop.kiteasset

# Sample specific bones with JSON output (ideal for AI scripts)
python scripts/run_with_watchdog.py --inactivity-timeout 120 -- .\build\Tools\KiteCooker\Release\KiteCooker.exe anim-inspect `
  Samples\LyraAniGym\Content\characters\Lyra_Manny\clips\MM_Unarmed_Walk_Fwd_Stop.kiteasset `
  --bones root,pelvis --keys --max-keys 8 --format json
```
Flags: `--bones <a,b>` (case-insensitive exact/substring match), `--keys` (evenly sampled up to `--max-keys`, default `8`), `--all-keys`, `--format <text|json>`, `--project <path.kiteproj>`.

#### 2. Selective bone edit workflow (`anim-unpack --bones` -> edit text -> `anim-pack --patch`)
This is the **recommended workflow for AI agents** because you only read/edit the few bones you need (~30 lines instead of 161 bones / 400,000 lines):
```powershell
# Step 1: Extract only the target bone(s) to a temporary readable text file
python scripts/run_with_watchdog.py --inactivity-timeout 120 -- .\build\Tools\KiteCooker\Release\KiteCooker.exe anim-unpack `
  Samples\LyraAniGym\Content\animations\Weap_Pistol_Fire\Weap_Pistol_Fire.kiteasset `
  --bones root --out .tmp_root_patch.kiteasset

# Step 2: Edit .tmp_root_patch.kiteasset directly using a text editor / edit_file tool

# Step 3: Patch ONLY those bone channels back into .animbin (all other bones & metadata stay bit-exact)
python scripts/run_with_watchdog.py --inactivity-timeout 120 -- .\build\Tools\KiteCooker\Release\KiteCooker.exe anim-pack `
  --patch .tmp_root_patch.kiteasset `
  Samples\LyraAniGym\Content\animations\Weap_Pistol_Fire\Weap_Pistol_Fire.kiteasset

# Step 4: Delete .tmp_root_patch.kiteasset
Remove-Item .tmp_root_patch.kiteasset
```

#### 3. Full clip unpack / repack (`anim-unpack` / `anim-pack`)
```powershell
# Unpack all bone channels to standalone text
python scripts/run_with_watchdog.py --inactivity-timeout 120 -- .\build\Tools\KiteCooker\Release\KiteCooker.exe anim-unpack `
  path\to\Clip.kiteasset --out Clip_unpacked.kiteasset

# Pack standalone text back into lean .kiteasset + .animbin (verifies round-trip automatically)
python scripts/run_with_watchdog.py --inactivity-timeout 120 -- .\build\Tools\KiteCooker\Release\KiteCooker.exe anim-pack `
  Clip_unpacked.kiteasset --out path\to\Clip.kiteasset
```
*(You can also pass `--in-place` to `anim-unpack` without `--bones`, or omit `--out` on `anim-pack <Clip.kiteasset>` to convert in-place.)*

#### 4. Batch migrate legacy inline clips to `.animbin` sidecars (`anim-pack --dir`)
```powershell
python scripts/run_with_watchdog.py --inactivity-timeout 120 -- .\build\Tools\KiteCooker\Release\KiteCooker.exe anim-pack `
  --dir Samples\LyraAniGym\Content\characters --recursive --project Samples\LyraAniGym\LyraAniGym.kiteproj
```
Skips clips that already use `channelDataRef:` unless `--force` is passed, verifies every converted clip reloads with exact channel/key counts, and prints before/after size summary.

#### 5. Inspect SkeletalMesh `.skelgeom` stats (`skel-inspect`)
```powershell
python scripts/run_with_watchdog.py --inactivity-timeout 120 -- .\build\Tools\KiteCooker\Release\KiteCooker.exe skel-inspect `
  Samples\LyraAniGym\Content\characters\Lyra_Manny\Lyra_Manny_Mesh.kiteasset --format json
```
Reports `vertexCount`, `triangleCount`, `boundsMin`/`boundsMax`, `deformationSupport`, `skinningMode`, `submeshes` (material slot & ref), `lods`, `morphTargets`, `clusterCount`, and optional `--bones` list.
