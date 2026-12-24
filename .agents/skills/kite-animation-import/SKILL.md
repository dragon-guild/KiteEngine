---
name: kite-animation-import
description: >-
  Headless CLI workflow for importing rigged skeletal characters (Skeleton,
  SkeletalMesh, .skelgeom, LODs, AnimatorController) and meshless AnimationClips
  from .fbx/.gltf/.glb sources via KiteCooker import-animation.
---

# Importing Skeletal Characters & Animation Clips (`KiteCooker import-animation`)

Read [`ANIMATION_IMPORT_GUIDE.md`](../../../docs/guides/ANIMATION_IMPORT_GUIDE.md) for all flags and `AssetLinter` rules. Always wrap CLI calls with `python scripts/run_with_watchdog.py --inactivity-timeout 120 -- ...`.

## Quick Runbook

1. **Probe bones/submeshes/clips first (`--dry-run --format json`):**
   ```powershell
   python scripts/run_with_watchdog.py --inactivity-timeout 120 -- .\build\Tools\KiteCooker\Release\KiteCooker.exe import-animation `
     --project Samples\AnimationDemo\AnimationDemo.kiteproj --source Tests\Fixtures\Soldier_Unified.glb --dry-run --format json
   ```
2. **Import rigged character (`--mode character`, optional `--starter-controller`):**
   ```powershell
   python scripts/run_with_watchdog.py --inactivity-timeout 120 -- .\build\Tools\KiteCooker\Release\KiteCooker.exe import-animation `
     --project MyGame\MyGame.kiteproj --source "D:\Characters\Hero.fbx" --name Hero --starter-controller --format json
   ```
3. **Import extra clips onto an existing Skeleton (`--mode motion --skeleton <relPath>`):**
   ```powershell
   python scripts/run_with_watchdog.py --inactivity-timeout 120 -- .\build\Tools\KiteCooker\Release\KiteCooker.exe import-animation `
     --project MyGame\MyGame.kiteproj --source "D:\Mocap\Run.fbx" --mode motion --skeleton characters/Hero/Hero_Skeleton.kiteasset --format json
   ```

## Inspecting & Editing `.animbin` AnimationClip Bone Keyframes

`AnimationClip` stores metadata (`Event`, `SyncMarker`, `FloatCurve`, `MotionWarpWindow`, `RootMotion`, `skeletonRef`, `duration`) directly as lean text in `.kiteasset` — edit those directly with text tools without running any CLI. Bone keyframe tracks (`Channel` / `PosKey` / `RotKey` / `ScaleKey`) are stored losslessly (`KABN` v1, float32 + LZ4) in the sibling `.animbin` sidecar referenced by `channelDataRef`.

Use `KiteCooker` for bone-track inspection and lossless text round-tripping (`--project` is auto-discovered):

```powershell
# 1. Inspect clip summary and specific bone keyframes
python scripts/run_with_watchdog.py --inactivity-timeout 120 -- .\build\Tools\KiteCooker\Release\KiteCooker.exe anim-inspect `
  path\to\Clip.kiteasset --bones root,pelvis --keys --format json

# 2. Extract only target bone(s) to readable text, edit text, then patch back (bit-exact for other bones)
python scripts/run_with_watchdog.py --inactivity-timeout 120 -- .\build\Tools\KiteCooker\Release\KiteCooker.exe anim-unpack `
  path\to\Clip.kiteasset --bones root --out .tmp_patch.kiteasset
# ... edit .tmp_patch.kiteasset ...
python scripts/run_with_watchdog.py --inactivity-timeout 120 -- .\build\Tools\KiteCooker\Release\KiteCooker.exe anim-pack `
  --patch .tmp_patch.kiteasset path\to\Clip.kiteasset

# 3. Full clip unpack / repack or batch directory conversion
python scripts/run_with_watchdog.py --inactivity-timeout 120 -- .\build\Tools\KiteCooker\Release\KiteCooker.exe anim-unpack path\to\Clip.kiteasset --out unpacked.kiteasset
python scripts/run_with_watchdog.py --inactivity-timeout 120 -- .\build\Tools\KiteCooker\Release\KiteCooker.exe anim-pack unpacked.kiteasset --out path\to\Clip.kiteasset
python scripts/run_with_watchdog.py --inactivity-timeout 120 -- .\build\Tools\KiteCooker\Release\KiteCooker.exe anim-pack --dir Samples\MyGame\Content\characters --recursive

# 4. Inspect SkeletalMesh (.skelgeom) vertex/tri counts, bounds, submeshes, LODs, morphs, and bones
python scripts/run_with_watchdog.py --inactivity-timeout 120 -- .\build\Tools\KiteCooker\Release\KiteCooker.exe skel-inspect `
  path\to\Hero_Mesh.kiteasset --format json
```
