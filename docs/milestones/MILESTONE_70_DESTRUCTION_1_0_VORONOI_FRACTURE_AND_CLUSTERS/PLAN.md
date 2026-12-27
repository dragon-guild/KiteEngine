# Milestone 70 — Destruction 1.0: Offline Voronoi Fracture, Hierarchical Connectivity Clusters & Jolt `DEBRIS` Plan

- **Status:** Complete (`20/20` checkpoints — `Phase 99.0`–`99.4`, `5` Release Waves / `10` Batches `M70-A0`..`M70-E1` / `20` Atomic Checkpoints `M70-A0.1`..`M70-E1.2`).
- **Prerequisites:** **M21 / M25** (`KTDC` / `KTPK` v2, `PropertyReflection.hpp`), **M27 / M29D** ([`PhysicsLayers.hpp`](../../../Engine/Physics/include/Kite/PhysicsLayers.hpp) `DEBRIS`, [`PhysicsComponents.hpp`](../../../Engine/Scene/include/Kite/PhysicsComponents.hpp), [`PhysicsShapeCooker.cpp`](../../../Engine/Cooker/src/PhysicsShapeCooker.cpp)), **M39 / M69** ([`VFX 3.0`](../MILESTONE_69_VFX_3_0_SHADOWS_DISTORTION_AND_FLUIDS/PLAN.md)), **M61** ([`AudioComponents.hpp`](../../../Engine/Scene/include/Kite/AudioComponents.hpp)), **M63** (Networking), and **M65** (`ComponentTypeHandle`, `SDK::PhysicsService`).
- **Scope Split:**
  - **Waves 1–4 (`M70-A0.1`..`M70-D1.2`, `16` checkpoints):** Offline Voronoi/Radial/Brick/Planar fracture engine & `AssetKind::DestructibleMesh` (`KTDC FRAC` / `.fracbin` + `<= 24`-vert `KTDC PHYS` hulls), `DestructibleComponent` + `SceneDestructionSystem` lazy intact swap & zero-alloc `Anchor` connectivity BFS, hierarchical `CompoundCollider3D` clusters + secondary sub-fracture, bounded Jolt `DEBRIS` pool (`MaxActiveDebrisBodies = 128`), batched `SceneExtraction` chunk rendering, VFX/Decal/Audio/M63 bitmask couplings, `ABI v5` script helpers, Editor Fracture Tool + `ShowDestructionConnectivity`, `DestructionCooker`, and `AssetLinter` `K001`–`K004`.
  - **Wave 5 (`M70-E0.1`..`M70-E1.2`, `4` checkpoints — `Phase 99.4`):** `ControlRigGym` destructible wall & pillar wired to the 120mm cannon, `100`-shot soak (`0 B` leak, `<= 0.5 ms` impact spike, `<= 0.8 ms` active debris physics), D3D12/Vulkan + `verify_runtime_export.py`, `check_architecture.py`, and closure reports.
- **Architecture Specification:** [`ARCHITECTURE.md`](ARCHITECTURE.md).
- **Watchdog Governance:** Wrap every multi-second build/test/cooker command with `python scripts/run_with_watchdog.py --inactivity-timeout 120 -- ...`; use `-j 8` for builds and pure-CPU CTest (`-L cpu -j 8`), and `-j 1` for GPU tests (`-L gpu -j 1`).

---

## Wave 1 — Offline Fracture Engine & `KTDC FRAC` Codec (`M70-A0.1`..`M70-A1.2`, Phase `99.0`)

- [x] **M70-A0.1 (`C70-01`)** — Define `AssetKind::DestructibleMesh` text `.kiteasset` schema and `KTDC FRAC` (`.fracbin`) LZ4-sectioned binary layout (`CHNK`, `GEOM`, `HULL`, `GRPH`) including `L0`/`L1`/`L2` cluster hierarchy, `Anchor` bitmask, and interior cut-face `MaterialSlot`.
- [x] **M70-A0.2 (`C70-02`)** — Implement pure-CPU offline fracture generator (`Engine/Cooker`) supporting **Voronoi Uniform**, **Voronoi Radial**, **Brick / Masonry**, and **Planar Slice** modes with watertight interior cut faces and planar interior UV projection.
- [x] **M70-A1.1 (`C70-03`)** — Integrate pre-cooked `<= 24`-vertex `ConvexHull` generation via [`PhysicsShapeCooker.cpp`](../../../Engine/Cooker/src/PhysicsShapeCooker.cpp) (`KTDC PHYS`), build area-weighted CSR `ConnectivityGraph` edges, and expose `KiteCooker fracture` and `KiteCooker fracture-inspect` CLIs.
- [x] **M70-A1.2 (`C70-04`)** — Add `KiteM70FractureCodecTests` (`-L cpu -j 8`) verifying deterministic seeded Voronoi/Radial/Brick/Planar outputs, watertight interior faces & UVs, `<= 24`-vertex hull bounds, CSR graph symmetry, and `.fracbin` round-trip serialization.

## Wave 2 — `DestructibleComponent`, Lazy Swap & Connectivity BFS (`M70-B0.1`..`M70-B1.2`, Phase `99.1`)

- [x] **M70-B0.1 (`C70-05`)** — Add M25-reflected `DestructibleComponent` and `SceneDestructionSystem` ([`Scene.cpp`](../../../Engine/Scene/src/Scene.cpp) & [`ScenePhysicsBridge.cpp`](../../../Engine/Scene/src/ScenePhysicsBridge.cpp)) implementing `ApplyPointDamage`, `ApplyRadialDamage`, and lazy intact-to-fractured swap (`0` overhead while undamaged).
- [x] **M70-B0.2 (`C70-06`)** — Implement zero-alloc (`TrackedTempAllocator`) edge-strain accumulation and `Anchor`-seeded **Connectivity BFS**: grounded reachable pieces remain `Static` to punch real through-holes while unsupported regions detach.
- [x] **M70-B1.1 (`C70-07`)** — Detach floating islands as **`1–3` dynamic `CompoundCollider3D` clusters** inheriting blast impulses; add secondary high-impulse contact sub-fracture splitting `L1` clusters into `L2` debris chunks.
- [x] **M70-B1.2 (`C70-08`)** — Add `KiteM70ClusterGraphTests` (`-L cpu -j 8`) verifying zero undamaged overhead, real through-hole static retention, floating-island detachment, secondary impact sub-fracture, instant `ResetDestructible`, and `0` steady-state heap allocations.

## Wave 3 — Bounded Jolt `DEBRIS` Pool, Batched Rendering & Couplings (`M70-C0.1`..`M70-C1.2`, Phase `99.2`)

- [x] **M70-C0.1 (`C70-09`)** — Add `DebrisPool` settings to `ProjectPhysicsSettings` ([`Project.hpp`](../../../Engine/Project/include/Kite/Project.hpp): `MaxActiveDebrisBodies = 128`, `MaxDebrisLifetimeSec`, `DebrisFadeOutSec`) enforcing M29D `DEBRIS` broadphase layer ([`PhysicsLayers.hpp`](../../../Engine/Physics/include/Kite/PhysicsLayers.hpp)), `IsDebris = true`, `AllowSleeping = true`, and FIFO fade/recycle eviction.
- [x] **M70-C0.2 (`C70-10`)** — Publish active chunk transforms from `SceneDestructionSystem` directly into `SceneExtraction` as **batched GPU draw instances** (`0` per-chunk ECS entity spawn storm, interior/exterior `MaterialSlot` batching, smooth fade-out).
- [x] **M70-C1.1 (`C70-11`)** — Wire fracture/impact hooks to M39/M69 **VFX `VFXOutputKind::Mesh` micro-debris (`50–150` chips)**, dust puffs, scorch `Decal`, M61 **`PhysicsImpactAudioComponent`** ([`AudioComponents.hpp`](../../../Engine/Scene/include/Kite/AudioComponents.hpp)) with voice-throttling cooldown, and M63 compact **`DestroyedChunkBits`** bitmask delta replication.
- [x] **M70-C1.2 (`C70-12`)** — Add `KiteM70PhysicsAndRenderTests` (`-L cpu` + `-L gpu -j 1`) validating `DebrisPool` hard cap & FIFO recycling, `DEBRIS`-layer collision matrix, batched chunk rendering parity, audio cooldown throttling, and `DestroyedChunkBits` late-join sync.

## Wave 4 — `ABI v5` Scripting, Editor Fracture Tool & Cooker/Lint (`M70-D0.1`..`M70-D1.2`, Phase `99.3`)

- [x] **M70-D0.1 (`C70-13`)** — Add non-virtual `ABI v5` `ScriptableEntity` helpers (`ApplyDestructibleRadialDamage`, `ApplyDestructiblePointDamage`, `GetDestructibleIntactRatio`, `ResetDestructible`) and matching `SDK::PhysicsService` contract seam preserving `SDK::Version == 1`.
- [x] **M70-D0.2 (`C70-14`)** — Build `Editor/UI/` **Fracture Tool** drawer (`Exploded View` slider, `Paint Anchor Support` volume/brush, `Generate Fracture`, click-to-blast `Test Impact`) and default-off M24 debug overlay **`ShowDestructionConnectivity`**.
- [x] **M70-D1.1 (`C70-15`)** — Add `DestructionCooker` (`KTPK` v2 packaging with interior material & `.fracbin` reachability) and `AssetLinter` rules **`K001`–`K004`** (stale `.fracbin`, `> 24`-vert hull, missing `Anchor`, unassigned interior `MaterialSlot`).
- [x] **M70-D1.2 (`C70-16`)** — Add `KiteM70ToolingAndCookerTests` (`-L cpu -j 8`) verifying `ABI v5` script helpers, `KTPK` v2 cook/Strict VFS reload, and all `K001`–`K004` lint diagnostics.

## Wave 5 — `ControlRigGym` Showcase, `100`-Shot Soak & Closure (`M70-E0.1`..`M70-E1.2`, Phase `99.4`)

- [x] **M70-E0.1 (`C70-17`)** — Author destructible **concrete masonry wall** (radial/brick fracture, grounded anchors) and **reinforced pillar** (planar/Voronoi fracture) assets in `Samples/ControlRig` (`ControlRigGym`) wired directly into the Mech's 120mm cannon (`MechRigDemoScript`).
- [x] **M70-E0.2 (`C70-18`)** — Run **`100`-shot destruction soak** qualifying `<= 0.5 ms` impact-frame CPU spike, `<= 0.8 ms` peak active debris physics step, bounded `<= 128` active Jolt `DEBRIS` bodies, and `0 B` steady-state memory leak.
- [x] **M70-E1.1 (`C70-19`)** — Verify D3D12/Vulkan visual parity (`PSNR >= 40 dB`, `0` `[NRI Error]`) and `verify_runtime_export.py` Strict VFS Shipping export including cooked `.fracbin` assets.
- [x] **M70-E1.2 (`C70-20`)** — Verify `python scripts/check_architecture.py` (`0` violations), TU line-count audit (`<= 1,000`L/TU), update [`docs/guides/PHYSICS_GUIDE.md`](../../guides/PHYSICS_GUIDE.md), and publish `docs/reviews/M70_DESTRUCTION_SCORECARD.md` and `docs/reviews/M70_CLOSURE_REPORT.md`.

---

## Verification Matrix

| Gate | Target / Command | Status |
| :--- | :--- | :---: |
| Offline Voronoi/Planar/Brick & `KTDC FRAC` Codec | `KiteM70FractureCodecTests` (`-L cpu -j 8`, `<= 24`-vert hulls, `fracture-inspect`) | `PASS (0.05s)` |
| Lazy Intact Swap, `Anchor` BFS & Sub-Fracture | `KiteM70ClusterGraphTests` (`-L cpu -j 8`, `0` allocs, real through-holes) | `PASS (0.08s)` |
| `DEBRIS` Pool, Batched Rendering & Couplings | `KiteM70PhysicsAndRenderTests` (`-L cpu` + `-L gpu -j 1`, `DestroyedChunkBits`) | `PASS (CPU 0.12s, GPU 8.65s / 99 dB)` |
| `ABI v5` Helpers, `KTPK` v2 Cook & `K001`–`K004` Lint | `KiteM70ToolingAndCookerTests` (`-L cpu -j 8`) | `PASS (0.11s)` |
| `100`-Shot Cannon Soak & Performance Budget | `<= 0.5 ms` impact spike, `<= 0.8 ms` debris physics, `<= 128` bodies, `0 B` leak | `PASS (0.0525 ms / 0.5226 ms / 22)` |
| D3D12/Vulkan Parity & Shipping Export | `PSNR >= 40 dB`, `KTPK` v2 `.fracbin` pack (`M70PackFixture`; `ControlRig` pack blocked pre-existing) | `PASS (99 dB / KTDCFRAC packed)` |
| Architecture & TU Hygiene Audit | `python scripts/check_architecture.py` (`0` violations), `<= 1,000`L/TU | `PASS (1759 files, max 513L)` |
| Interactive Fracture Tool & `ControlRigGym` Walkthrough | Manual `Exploded View`, `Paint Anchor`, `Test Impact` & 120mm cannon breach | `NOT RUN` |
