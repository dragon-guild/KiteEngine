---
name: kite-model-import
description: >-
  Headless CLI workflow for importing static 3D models (.fbx, .glb, .gltf, .obj,
  .kiteasset) into KiteEngine projects as ModelPackage/Mesh .kiteasset assets,
  wired Prefabs, and .kitescene entities via KiteCooker import-model.
---

# Importing Static 3D Models (`KiteCooker import-model`)

Always read [`MODEL_IMPORT_GUIDE.md`](../../../docs/guides/MODEL_IMPORT_GUIDE.md) before scanning importer source code, and wrap every command with `python scripts/run_with_watchdog.py --inactivity-timeout 120 -- ...`.

## Scope Check

- Use `import-model` (alias `import`) for **static 3D props and multi-part assemblies**.
- Do **not** use `import-model` for pure texture-sets or Fab surface swatches (use [`kite-material-import`](../kite-material-import/SKILL.md) / `KiteCooker import-material`).
- Do **not** use `import-model` for rigged characters or animation takes (use [`kite-animation-import`](../kite-animation-import/SKILL.md) / `KiteCooker import-animation`).

## Quick Runbook

1. **Dry-run discovery first (`--dry-run --format json`):**
   ```powershell
   python scripts/run_with_watchdog.py --inactivity-timeout 120 -- .\build\Tools\KiteCooker\Release\KiteCooker.exe import-model `
     --project Samples\Sandbox\Sandbox.kiteproj --source "D:\ExternalPacks\SomeProp" --prefab --dry-run --format json
   ```
2. **Execute conversion (mesh + `.cache/*.kitebin` + optional `--prefab` / `--scene`):**
   ```powershell
   python scripts/run_with_watchdog.py --inactivity-timeout 120 -- .\build\Tools\KiteCooker\Release\KiteCooker.exe import-model `
     --project Samples\Sandbox\Sandbox.kiteproj --source "D:\ExternalPacks\SomeProp" --name CleanProp --max-res 2048 --prefab --format json
   ```
3. Confirm `"status":"pass"` and `"lintErrorCount":0`. If physics is needed after import, consult [`PHYSICS_GUIDE.md`](../../../docs/guides/PHYSICS_GUIDE.md).

## Inspecting & Packing Static Mesh `.meshbin` Sidecars

New imports store static mesh metadata in lean `.kiteasset` text and lossless geometry (`KMSH` v1, float32/uint32 + LZ4) in sibling `<Mesh>.meshbin` referenced by `geometryRef`. Edit metadata (`bounds`, `patternMode`, `tileScale`, `colorPrimary`, `colorSecondary`) directly in `.kiteasset`; use `KiteCooker` for geometry inspection/round-tripping:

```powershell
# Inspect Mesh or ModelPackage stats
python scripts/run_with_watchdog.py --inactivity-timeout 120 -- .\build\Tools\KiteCooker\Release\KiteCooker.exe mesh-inspect `
  path\to\Mesh.kiteasset --format json

# Unpack / repack geometry losslessly or batch-migrate a folder
python scripts/run_with_watchdog.py --inactivity-timeout 120 -- .\build\Tools\KiteCooker\Release\KiteCooker.exe mesh-unpack path\to\Mesh.kiteasset --out unpacked.kiteasset
python scripts/run_with_watchdog.py --inactivity-timeout 120 -- .\build\Tools\KiteCooker\Release\KiteCooker.exe mesh-pack unpacked.kiteasset --out path\to\Mesh.kiteasset
python scripts/run_with_watchdog.py --inactivity-timeout 120 -- .\build\Tools\KiteCooker\Release\KiteCooker.exe mesh-pack --dir Samples\MyGame\Content\models --recursive
```
