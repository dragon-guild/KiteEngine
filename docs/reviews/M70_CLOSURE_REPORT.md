# Milestone 70 — Destruction 1.0 Closure Report

- **Milestone:** `M70` (`Phase 99.0`–`99.4`)
- **Status:** **Complete (`20/20` checkpoints)** — `5` Waves / `10` Batches (`M70-A0`..`M70-E1`)
- **Architecture:** [`ARCHITECTURE.md`](../milestones/MILESTONE_70_DESTRUCTION_1_0_VORONOI_FRACTURE_AND_CLUSTERS/ARCHITECTURE.md)
- **Plan:** [`PLAN.md`](../milestones/MILESTONE_70_DESTRUCTION_1_0_VORONOI_FRACTURE_AND_CLUSTERS/PLAN.md)
- **Scorecard:** [`M70_DESTRUCTION_SCORECARD.md`](M70_DESTRUCTION_SCORECARD.md)
- **User Guide:** [`PHYSICS_GUIDE.md`](../guides/PHYSICS_GUIDE.md)

## Delivered Batches & Commits (`main`)

| Batch | Checkpoints | Commit | Summary |
| :--- | :--- | :---: | :--- |
| `M70-A0` | `C70-01`, `C70-02` | `ba27f54bf` | `AssetKind::DestructibleMesh`, `KTDCFRAC` v1 LZ4 `.fracbin` codec, symmetric CSR graph, 4-mode offline `FractureGenerator` with watertight interior caps & `<= 24`-vert hulls |
| `M70-A1` | `C70-03`, `C70-04` | `b078c5661` | Offline `KTDC PHYS` `ConvexHull` cooking, `KiteCooker fracture`/`fracture-inspect` CLIs, `KiteM70FractureCodecTests` |
| `M70-B0` | `C70-05`, `C70-06` | `0a9ed8eba` | M25-reflected `DestructibleComponent` + `DestroyedChunkBits`, `SceneDestructionSystem` lazy intact swap & zero-alloc `Anchor` BFS, `Scene.cpp` wiring |
| `M70-B1` | `C70-07`, `C70-08` | `d472348a5` | Dynamic M29D `DEBRIS` compound clusters, deferred `L1->L2` sub-fracture, FIFO pool eviction, `KiteM70ClusterGraphTests` |
| `M70-C0` | `C70-09`, `C70-10` | `01ebc581a` | `ProjectPhysicsSettings` `DebrisPool` config/YAML, lazy per-chunk/material-slot `SceneExtraction_Destruction.cpp`, intact mesh skipping when fractured |
| `M70-C1` | `C70-11`, `C70-12` | `b86d7865a` | `PhysicsImpactAudioComponent` cooldown counter coupling, fixed sparse YAML / cap clamp / late-join bitmask wipe bugs, `KiteM70PhysicsAndRenderTests` (CPU + GPU `99 dB` D3D12/Vulkan parity) |
| `M70-D0` | `C70-13`, `C70-14` | `d490b703b` | `ABI v5` `ScriptableEntity` helpers, `SDK::PhysicsService` tail seam (`SDK::Version == 1`), `ShowDestructionConnectivity` debug overlay, decoupled `Editor/UI/src/DestructionInspector.cpp` |
| `M70-D1` | `C70-15`, `C70-16` | `7c164eb5f` | `DestructionCooker` (`KTPK` v2 packaging), `AssetLinter_Destruction.cpp` (`K001`–`K004`), `KiteM70ToolingAndCookerTests` |
| `M70-E0` | `C70-17`, `C70-18` | `685ecc805` | `ControlRigGym` `DEST_ConcreteWall` & `DEST_ReinforcedPillar`, `MechRigDemoScript::SpawnExplosion` radial blast wiring, `0/0` lint, `100`-shot soak |
| `M70-E1` | `C70-19`, `C70-20` | *(this commit)* | `FractureCli.cpp` boundary fix (`GenerateStandalone`), full CPU/GPU/Soak/Arch/`KTPK` v2 verification, `PHYSICS_GUIDE.md`, scorecard & closure report |

## Bugs Caught & Fixed During Verification

1. `ProjectSerializer::AppendSparsePhysicsSettingsYaml` omitted `MaxActiveDebrisBodies`, `MaxDebrisLifetimeSec`, and `DebrisFadeOutSec` during sparse YAML save (caught by `KiteM70PhysicsAndRenderTests`).
2. `SceneDestructionSystem::EnforceDebrisPoolCap` clamped cap with `std::max(16u, ...)`, ignoring smaller test caps (changed to `std::max(1u, ...)` while serializer keeps `[16, 1024]`).
3. `SceneDestructionSystem::EnsureFractured` cleared `dc.DestroyedChunkBits` even when called from `ApplyDestroyedChunkMask` for late-join sync (added `clearDestroyedBits` parameter).
4. `DestructionCooker::CollectReferencedAssetPaths` emitted sibling `.fracbin` as an optional graph edge, producing spurious `LINT_MISSING_OPTIONAL_REF` warnings in `ControlRigGym` (removed; sibling `.fracbin` is validated and packed directly alongside the `.kiteasset`).
5. `Tools/KiteCooker/src/FractureCli.cpp` directly included `Kite/PhysicsEngine.hpp` outside the declared boundary (moved into `FractureGenerator::GenerateStandalone` inside `Engine/Cooker`).
6. `DestructionInspector.cpp` passed `--out` instead of `--output` to `KiteCooker fracture` (corrected to `--output`).

## Full Production Upgrade Follow-Up (`M70-Full`)

- **Inline pre-cooked `KTDC PHYS` `ConvexHull` restoration:** Added `CompoundSubShapeDesc::CookedShapeBytes` (`Engine/Physics/include/Kite/PhysicsScene.hpp`) + `RestoreCookedShapeFromBytesInternal` (`Engine/Physics/src/PhysicsShapes.cpp`) and switched `SceneDestructionSystem_Physics.cpp` to restore pre-cooked hulls directly from `.fracbin` (`cookedRestores=1`, `Box` fallback if absent).
- **Exact intact-to-fractured transform alignment & Strict VFS:** Added `ComputeAssetBaseTransform` for `builtin://cube` destructibles (zero jump on breach; `intactVsBreachPSNR=28.8353 dB`), Strict VFS `.fracbin` loading, and `InvalidateAssetCache`.
- **Real through-hole verification:** `Test_M70ClusterGraph.cpp` steps 30 ticks post-breach and asserts `!rayHit` (`holeRayHit=NO`).
- **Automatic VFX mesh chips, dust & scorch decals:** Added `SceneVFXSystem::TriggerDestructionDebrisBurst` (`50–150` `VFXOutputKind::Mesh` chips + billboard dust) and bounded 16-entry FIFO scorch `DecalVolumeComponent` ring (`vfxChips=672`, `scorchDecals=10`, cleaned to `0` on `Clear()`).
- **`DebrisPool` wiring & Editor Fracture Tool upgrades:** Wired `ProjectPhysicsSettings` `DebrisPool` into `EditorSession.cpp`, `EditorModals.cpp`, and `RuntimeLayer.cpp`; added live `Exploded View` & `Anchor Support Box` preview (`SceneDestructionSystem` + `SceneExtraction_Visibility` + `DestructionInspector.cpp`), `Destruction Connectivity` menu toggle (`EditorMenuBar.cpp` + `ViewportController.cpp`), `--anchor-box` & `--source` AABB fitting in `FractureCli.cpp`, explicit `K002` lint verification (`K001=1 K002=1 K003=1 K004=1`), and rebuilt live `Samples/ControlRig/Intermediate/Scripts/bin/Release/KiteScripts.dll`.

## Explicitly `NOT RUN` / Pre-Existing Disclosures

- **Interactive Editor GUI walkthrough** (manual Fracture Tool sliders, `Exploded View`, `Test Impact`, and live 120mm cannon fire against `DestructibleWall_Concrete` / `DestructiblePillar_Reinforced` in `ControlRigGym`): `NOT RUN`.
- **Second-vendor discrete GPU parity** (AMD/Intel GPU): `NOT RUN` (verified on NVIDIA GeForce RTX 3070 D3D12 & Vulkan).
- **`Samples/ControlRig` full Shipping `Data.kitepak` pack**: blocked by pre-existing `Missing native skeleton asset: characters/Mech/Mech_Skeleton.kiteasset` (unrelated to M70). Verified `KTPK` v2 Shipping packaging of `DestructibleMesh` `.kiteasset` + `.fracbin` (`KTDCFRAC`) cleanly via `M70PackFixture` (`exit=0`, `1058` assets, `903` shaders, `44,435,793 B`).
