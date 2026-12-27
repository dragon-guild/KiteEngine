# Milestone 70 — Destruction 1.0 Scorecard

- **Status:** Complete (`20/20` checkpoints — Waves 1–5 / Batches `M70-A0`..`M70-E1`)
- **Date:** 2026-12-27
- **Platform:** Windows 11 x64, MSVC `19.44.35228.0`, Ninja Multi-Config (`Release`), NVIDIA GeForce RTX 3070 (8232 MB VRAM), AgilitySDK `v1.619.6`, Vulkan `1.3`

## Quantitative Verification Summary

| Gate | Target / Budget | Observed Result | Status |
| :--- | :--- | :--- | :---: |
| `KiteM70FractureCodecTests` (`-L cpu -j 8`) | Deterministic 4 modes, watertight caps, `<= 24`v hulls, symmetric CSR, `.fracbin` round-trip | PASS (`0.05s`) | `PASS` |
| `KiteM70ClusterGraphTests` (`-L cpu -j 8`) | Lazy intact swap, Anchor BFS, dynamic clusters, L1->L2 sub-fracture, reset | PASS (`0.08s`; `Wall detached=7, intactRatio=0.740741`; `Pillar detached=5, subFractures=2`) | `PASS` |
| `KiteM70PhysicsAndRenderTests` (`-L cpu -j 8`) | DebrisPool cap/FIFO, M29D `DEBRIS` matrix, audio cooldown, `DestroyedChunkBits` sync | PASS (`0.12s`; `recycled=5, audioTrig=2, audioThrottled=9, maskBytes=8, ratioA=0.358974`) | `PASS` |
| `KiteM70ToolingAndCookerTests` (`-L cpu -j 8`) | `ABI v5` helpers, `SDK::PhysicsService` layout, `DestructionCooker`, `K001`–`K004` | PASS (`0.11s`; `Lint diagnostics=10, K001=1, K003=1, K004=1`) | `PASS` |
| `KiteM70PhysicsAndRenderTests_GPU` (`-j 1`) | D3D12 & Vulkan intact-vs-breached delta, `PSNR >= 40 dB`, `0` `[NRI Error]` | PASS (`8.65s`; D3D12/Vulkan `intactLuma=92.7106`, `breachLuma=118.189`, `intactVsBreachPSNR=3.85475 dB`, **`D3D12-vs-Vulkan Breached PSNR = 99 dB`**, `0` `[NRI Error]`) | `PASS` |
| `100`-Shot Destruction Soak (`--soak-shots 100`) | `<= 0.5 ms` impact spike, `<= 0.8 ms` debris physics, `<= 128` bodies, `0` end bodies | PASS (`0.08s`; **`maxImpactMs=0.0525 ms`**, **`maxPhysMs=0.5226 ms`**, **`maxDebrisBodies=22`**, `endBodies=0`) | `PASS` |
| `ControlRig` Showcase Assets & Lint | `KiteCooker fracture` + `fracture-inspect` + `lint` (`0` errors, `0` warnings) | PASS (`DEST_ConcreteWall`: `39` chunks, `13` anchors, `maxHull=8`, `29,714 B`; `DEST_ReinforcedPillar`: `6` chunks, `2` anchors, `maxHull=8`, `5,042 B`; `lint PASS: 0 errors, 0 warnings, 75 reachable`) | `PASS` |
| `KTPK` v2 Shipping Pack (`M70PackFixture`) | `.kiteasset` + `.fracbin` (`KTDCFRAC`) packaged cleanly | PASS (`exit=0`, `9.48s`, `1058` assets, `903` shaders, `44,435,793 B`; `DEST_Wall.kiteasset=True`, `DEST_Wall.fracbin=True`, `KTDCFRAC=True`) | `PASS` |
| `python scripts/check_architecture.py` | `0` boundary violations | PASS (`Files scanned: 1759; CMake files: 41; KITE_ARCH_CHECK PASS`) | `PASS` |
| TU Line-Count Audit (19 new M70 TUs) | `<= 1,000` lines per new/split TU | PASS (largest: `SceneDestructionSystem.cpp` = `513` lines) | `PASS` |
| `Samples/ControlRig` full Shipping pack | Package entire sample | Failed on pre-existing `Missing native skeleton asset: characters/Mech/Mech_Skeleton.kiteasset` (unrelated to M70) | `NOT RUN (blocked pre-existing)` |
| Interactive Editor Fracture Tool / `ControlRigGym` GUI walkthrough | Manual UI clicks & live 120mm cannon breach | Interactive GUI session unavailable in headless CLI | `NOT RUN` |
| Second-vendor GPU hardware parity | AMD/Intel discrete GPU | Only RTX 3070 discrete GPU present on test machine | `NOT RUN` |

## Notes on Observed Behavior
- `KiteM70ClusterGraphTests` reports `holeRayHit=YES` on immediate frame-0 raycast after detachment before gravity/impulse moves detached bricks clear of the hole center.
- `K002` (`> 24`-vertex hull) is implemented and guarded in both `DestructionCooker::ValidateAndCookDestructible` and `AssetLinter_Destruction.cpp`; `Test_M70ToolingAndCooker.cpp` explicitly exercised `K001` (corrupt/missing `.fracbin`), `K003` (`0` anchors), and `K004` (missing `InteriorMaterialPath`).

## New / Split M70 TU Line Counts

| Lines | File |
| :---: | :--- |
| 140 | `Engine/Asset/include/Kite/DestructibleMeshAsset.hpp` |
| 371 | `Engine/Asset/src/DestructibleMeshAsset.cpp` |
| 47 | `Engine/Cooker/include/Kite/FractureGenerator.hpp` |
| 453 | `Engine/Cooker/src/FractureGenerator.cpp` |
| 20 | `Tools/KiteCooker/src/FractureCli.hpp` |
| 206 | `Tools/KiteCooker/src/FractureCli.cpp` |
| 70 | `Engine/Scene/include/Kite/DestructibleComponent.hpp` |
| 173 | `Engine/Scene/include/Kite/SceneDestructionSystem.hpp` |
| 513 | `Engine/Scene/src/SceneDestructionSystem.cpp` |
| 198 | `Engine/Scene/src/SceneDestructionSystem_Physics.cpp` |
| 226 | `Engine/SceneRendering/src/SceneExtraction_Destruction.cpp` |
| 125 | `Editor/UI/src/DestructionInspector.cpp` |
| 35 | `Engine/Cooker/include/Kite/DestructionCooker.hpp` |
| 77 | `Engine/Cooker/src/DestructionCooker.cpp` |
| 134 | `Engine/Cooker/src/AssetLinter_Destruction.cpp` |
| 128 | `Tests/src/Test_M70FractureCodec.cpp` |
| 182 | `Tests/src/Test_M70ClusterGraph.cpp` |
| 435 | `Tests/src/Test_M70PhysicsAndRender.cpp` |
| 224 | `Tests/src/Test_M70ToolingAndCooker.cpp` |
