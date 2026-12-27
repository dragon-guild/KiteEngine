# Milestone 70 — Destruction 1.0: Offline Voronoi Fracture, Hierarchical Connectivity Clusters & Jolt `DEBRIS` Architecture

- **Milestone:** `M70` (`Phase 99.0`–`99.4`)
- **Status:** Planned (`0/20` checkpoints — `5` Release Waves / `10` Batches `M70-A0`..`M70-E1` / `20` Atomic Checkpoints `M70-A0.1`..`M70-E1.2`, covering `20` Canonical Requirements `C70-01`..`C70-20`; **Waves 1–4 Offline Voronoi/Planar/Brick Fracture (`KTDC FRAC`), Lazy Intact Swap & Strain/Anchor Connectivity BFS, Bounded Jolt `DEBRIS` Pool / Batched Chunk Rendering / VFX+Audio+Net Couplings, `ABI v5` Script Helpers & Editor Fracture Tool**, **Wave 5 `ControlRigGym` Destructible Wall/Pillar Showcase, `100`-Shot Soak & Closure**).
- **Plan:** [`PLAN.md`](PLAN.md)
- **Prerequisites:**
  - `M21` / `M25` (`KTDC` / `KTPK` v2 cooking, `AssetSerializer`, `PropertyReflection.hpp` `TypeDescriptor`, `SceneTransactionHistory`)
  - `M27` / `M29D` ([`PhysicsLayers.hpp`](../../../Engine/Physics/include/Kite/PhysicsLayers.hpp) `DEBRIS` broadphase layer, [`PhysicsComponents.hpp`](../../../Engine/Scene/include/Kite/PhysicsComponents.hpp) `IsDebris`, `AllowSleeping`, `CompoundCollider3D`, `ConvexHull`; [`PhysicsShapeCooker.cpp`](../../../Engine/Cooker/src/PhysicsShapeCooker.cpp) `KTDC PHYS`; [`ScenePhysicsBridge.cpp`](../../../Engine/Scene/src/ScenePhysicsBridge.cpp); [`PHYSICS_GUIDE.md`](../../guides/PHYSICS_GUIDE.md))
  - `M39` / `M69` ([`Visual FX 3.0`](../MILESTONE_69_VFX_3_0_SHADOWS_DISTORTION_AND_FLUIDS/ARCHITECTURE.md) — `VFXOutputKind::Mesh` micro-debris, dust puffs, scorch `Decal`, shadowed explosions)
  - `M61` ([`AudioComponents.hpp`](../../../Engine/Scene/include/Kite/AudioComponents.hpp) — `PhysicsImpactAudioComponent` debris impact SFX)
  - `M63` (`NetworkIdentityComponent`, compact delta bitmask replication)
  - `M65` (`ComponentTypeHandle`, `SDK::PhysicsService` contract seam)

---

## 1. Motivation, Industry Pattern Audit & System Data Flow

When a cannon shell, explosion, or heavy impact strikes a wall or pillar, KiteEngine currently relies on intact static colliders (`CollisionShapeType::Mesh`, Static-only) plus VFX puffs. Industry-standard real-time destruction (**Option 3** — matching the core runtime architecture of **UE5 Chaos `GeometryCollection`**, **NVIDIA Blast**, **Frostbite Destruction**, and **Havok Destruction**) achieves cinematic structural breaches at high frame rates by separating **heavy offline fracturing** from **ultra-lightweight runtime cluster detachment**:

1. **Offline Fracture & Pre-Cooked Convex Hulls (`0 ms` Runtime CSG):** All Voronoi/planar/brick slicing, watertight interior cut-face generation, planar UV assignment, weighted connectivity graphs, and `<= 24`-vertex `ConvexHull` (`KTDC PHYS`) cooking happen offline inside `KiteCooker fracture`, eliminating unpredictable runtime Boolean/hull-generation stalls.
2. **Zero Undamaged Cost (Intact Swap):** Undamaged walls render as a single intact static mesh backed by a single static collider (`0` extra draw calls, `0` extra bodies). The fractured representation activates lazily only on the first qualifying impact.
3. **Structural Connectivity & Grounded Holes:** A weighted `ConnectivityGraph` plus authored `Anchor` bitmask keeps grounded masonry pieces **`Static`** so shells punch realistic through-holes, while unsupported floating islands detach cleanly as **`1–3` `CompoundCollider3D` clusters** that sub-fracture into individual `DEBRIS` chunks on secondary high-impulse impacts.
4. **Bounded Jolt `DEBRIS` Budget & Batched Rendering:** Loose chunks spawn on M29D's existing `DEBRIS` broadphase layer (colliding only with `NON_MOVING` + `MOVING`, skipping `DEBRIS`↔`DEBRIS` and `STATIC_SENSOR`), sleep aggressively (`AllowSleeping = true`), obey a global `DebrisPool` cap (`MaxActiveDebrisBodies = 128`), and render via batched GPU chunk transforms rather than spawning 100 full ECS entities.

```mermaid
flowchart TD
    SRC["Source Static Mesh (.kiteasset / .meshbin)"] --> FRAC["KiteCooker fracture (Voronoi / Radial / Brick / Planar)"]
    FRAC --> BIN["AssetKind::DestructibleMesh (KTDC FRAC + .fracbin + KTDC PHYS <=24v Hulls)"]
    BIN --> COOK["DestructionCooker (KTPK v2 Strict VFS Package)"]
    IMP["ApplyPointDamage / ApplyRadialDamage (Script / Cannon / Physics)"] --> SYS["SceneDestructionSystem (Lazy Intact Swap)"]
    BIN --> SYS
    SYS --> BFS["Zero-Alloc Strain + Anchor Connectivity BFS (TrackedTempAllocator)"]
    BFS -->|"Grounded Pieces"| STAT["Keep Static Compound (Real Through-Hole)"]
    BFS -->|"Detached Islands"| CLUS["1-3 CompoundCollider3D Clusters (Sub-Fracture on Secondary Hit)"]
    BFS -->|"Loose Chunks"| POOL["Bounded Jolt DEBRIS Pool (MaxActiveDebrisBodies = 128, AllowSleeping)"]
    POOL --> EXT["Batched Chunk Instances in SceneExtraction (0 Entity Spawn Storm)"]
    SYS --> FX["M39/M69 VFX Mesh Chips (50-150) + Dust + Scorch Decal + M61 Impact Audio"]
    SYS --> NET["M63 Compact DestroyedChunkBits Bitmask Delta Sync"]
    ED["Editor Fracture Tool (Exploded View / Paint Anchors / Test Impact)"] --> FRAC
```

### Non-Negotiable AI Implementation Invariants
1. **Zero Runtime CSG / Hull Cooking:** Gameplay destruction performs zero mesh Booleans and zero `ConvexHull` cooking at runtime. Total impact-frame CPU spike target is **`<= 0.5 ms`**.
2. **Zero Undamaged Overhead:** Intact `DestructibleComponent` entities consume exactly `1` static mesh draw and `1` static collider — identical to normal static props until damaged.
3. **Strict Jolt Header Isolation:** `<Jolt/...>` never leaves `Engine/Physics` or `Engine/PhysicsDebug` (`python scripts/check_architecture.py` `0` violations).
4. **TU Size Hygiene (`<= 1,000` Lines):** Every new or modified `.cpp`/`.hpp` TU stays `<= 1,000` lines.
5. **Bounded `DebrisPool` & Zero Steady-State Allocations:** Runtime strain propagation, `Anchor` connectivity BFS, and chunk transform extraction allocate strictly from `TrackedTempAllocator` / fixed-capacity pools (`0` steady-state heap allocs). Global active debris bodies stay strictly bounded (`MaxActiveDebrisBodies = 128`, FIFO fade/recycle when exceeded, `0 B` leak across 100+ shots).
6. **ABI & Engine Contract Stability:** Preserves `KITE_SCRIPT_ABI_VERSION == 5` and `SDK::Version == 1`. Uses M29D `DEBRIS` layer in [`PhysicsLayers.hpp`](../../../Engine/Physics/include/Kite/PhysicsLayers.hpp) with zero broadphase layer breaking changes.

---

## 2. Core Subsystems & Exact Data Contracts

### 2.1 Offline Fracture Engine & `AssetKind::DestructibleMesh` (`KTDC FRAC` / `.fracbin`)
- **Asset & Binary Layout (`KTDC FRAC` + `.fracbin`):**
  - Metadata lives in text `.kiteasset` (`AssetKind::DestructibleMesh`): source mesh ref, interior cut-face `MaterialSlot`, damage thresholds per cluster level (`L0` intact -> `L1` macro-clusters -> `L2` debris chunks), fracture seed/mode, and `Anchor` bounds/overrides.
  - Geometry, collision, and topology live in sibling `.fracbin` (`KTDC` 4CC **`FRAC`**, LZ4-compressed sections):
    - `CHNK`: Per-chunk transforms, rest centroids, volumes/masses, parent/child cluster hierarchy (`L0`/`L1`/`L2`), default `Anchor` bitmask, and batched submesh ranges.
    - `GEOM`: Watertight exterior + freshly generated interior cut-face vertices/normals/tangents and **planar-projected interior UVs** assigned to a dedicated interior `MaterialSlot` (e.g., exposed concrete/rebar/wood).
    - `HULL`: Pre-cooked **`<= 24`-vertex `ConvexHull`** shapes via existing [`PhysicsShapeCooker.cpp`](../../../Engine/Cooker/src/PhysicsShapeCooker.cpp) (`KTDC PHYS`) so runtime physics instantiation is an instant deserialization/handle bind.
    - `GRPH`: Symmetric weighted **`ConnectivityGraph`** CSR adjacency (`edgeWeight` proportional to shared cut-face contact area and authored material strength).
- **Offline Fracture Modes (`KiteCooker fracture`):**
  - **Voronoi Uniform** (concrete rubble, boulders, plaster walls).
  - **Voronoi Radial** (concentrated shatter sites around an authored impact point for glass, stone slabs, and reinforced bunkers).
  - **Brick / Masonry Pattern** (grid-staggered block fracture aligned to mortar seams).
  - **Planar Slice** (clean directional cuts for timber beams, pillars, and metal girders).
- **Headless Inspection CLI:** `KiteCooker fracture-inspect <asset.kiteasset>` reports chunk count per level, interior/exterior triangle ratio, max vertices per `ConvexHull` (`<= 24`), CSR edge count, anchor count, and `.fracbin` compressed/uncompressed sizes.

### 2.2 `DestructibleComponent`, Lazy Intact Swap & Strain/Anchor Connectivity BFS
- **M25-Reflected `DestructibleComponent`:**
  - Fields: `DestructibleAssetRef`, `DamageScale` (`float = 1.0`), `ClusterDamageThreshold[3]`, `ImpulseToDamageScale`, `SpawnDebrisFX` (`bool = true`), `EnableSecondarySubFracture` (`bool = true`), `DebrisLifetimeSec` (`float = 12.0`), `FadeOutSec` (`float = 2.0`), and runtime state (`bool IsFractured`, `float IntactRatio`).
- **Damage API (`SceneDestructionSystem`):**
  - `ApplyPointDamage(entity, worldPoint, worldDir, damage, impulse)`
  - `ApplyRadialDamage(worldCenter, radius, damage, impulse, falloff)`
  - Hooks directly into cannon projectile hits, explosion blasts, and high-energy Jolt contact callbacks.
- **Lazy Intact Swap & Zero-Alloc Connectivity BFS:**
  - First damage exceeding `ClusterDamageThreshold[0]` atomically swaps the entity's intact static render mesh & single static collider to its pre-cooked fractured state (`ScenePhysicsBridge` in [`ScenePhysicsBridge.cpp`](../../../Engine/Scene/src/ScenePhysicsBridge.cpp)).
  - Applies radial/point strain to affected `ConnectivityGraph` edges (severing edges whose accumulated strain exceeds `edgeWeight`).
  - Runs zero-alloc **`TrackedTempAllocator` BFS** seeded from all intact **`Anchor`** chunks:
    - **Reachable from `Anchor`:** Remains in a **`Static`** compound body/draw state — punching a **real physical & visual through-hole** in walls while surrounding masonry stays solidly anchored.
    - **Unreachable (floating islands):** Detached as **`1–3` dynamic `CompoundCollider3D` clusters** (inheriting linear/angular blast impulse). When a falling cluster suffers secondary impact exceeding `ClusterDamageThreshold[1]`, it sub-fractures into individual `L2` debris chunks.

### 2.3 Bounded Jolt `DEBRIS` Pool, Batched Rendering & Ecosystem Couplings
- **Global `DebrisPool` (`ProjectPhysicsSettings` in [`Project.hpp`](../../../Engine/Project/include/Kite/Project.hpp)):**
  - Configurable `MaxActiveDebrisBodies` (default **`128`**), `MaxDebrisLifetimeSec` (`12.0`), `DebrisFadeOutSec` (`2.0`).
  - Every spawned loose chunk uses `RigidBody3D::IsDebris = true` and `AllowSleeping = true` ([`PhysicsComponents.hpp`](../../../Engine/Scene/include/Kite/PhysicsComponents.hpp)), routed to M29D's **`DEBRIS` broadphase layer** ([`PhysicsLayers.hpp`](../../../Engine/Physics/include/Kite/PhysicsLayers.hpp)) so chunks collide with floors/walls/characters/vehicles while skipping `DEBRIS`↔`DEBRIS` and `STATIC_SENSOR` narrowphase.
  - When active count exceeds budget, the oldest/farthest sleeping (or lowest-priority) chunk smoothly shrinks/fades and returns its physics body slot to the pool (`0` leaks).
- **Batched Chunk Rendering (`SceneExtraction`):**
  - Rather than spawning 50–150 ECS entities per wall, `SceneDestructionSystem` publishes a compact array of `(ChunkMeshSlice, WorldTransform, FadeAlpha)` directly to `SceneExtraction` as instanced/batched draw data (`0` EnTT churn, `<= 2` draw calls per destructible material slot).
- **Ecosystem Couplings:**
  - **VFX (M39 / M69):** Impact triggers `VFXOutputKind::Mesh` micro-debris (`50–150` non-physics bouncing chips), directional dust puffs, and persistent scorch `Decal` projection around the breach rim.
  - **Audio (M61):** Structural fracture burst cue + per-chunk **`PhysicsImpactAudioComponent`** ([`AudioComponents.hpp`](../../../Engine/Scene/include/Kite/AudioComponents.hpp)) throttled by cooldown/energy to avoid audio voice storms.
  - **Networking (M63):** Compact **`DestroyedChunkBits`** bitmask delta replication per `DestructibleComponent` (1 bit per chunk — e.g., `16 B` covers `128` chunks), guaranteeing deterministic breach visibility for late-joining/remote clients without replicating individual falling rubble bodies.

### 2.4 `ABI v5` Script Helpers, Editor Fracture Tool, `DestructionCooker` & `AssetLinter` (`K001`–`K004`)
- **Non-Virtual `ABI v5` `ScriptableEntity` Helpers (`KITE_SCRIPT_ABI_VERSION == 5`):**
  - `ApplyDestructibleRadialDamage(glm::vec3 center, float radius, float damage, float impulse)`
  - `ApplyDestructiblePointDamage(Entity entity, glm::vec3 point, glm::vec3 dir, float damage, float impulse)`
  - `GetDestructibleIntactRatio(Entity entity)`
  - `ResetDestructible(Entity entity)` (instant reset back to undamaged intact swap for gyms/round restarts)
  - Companion `SDK::PhysicsService` / contract seam preserving `SDK::Version == 1`.
- **Editor Fracture Tool (`Editor/UI/`):**
  - Interactive inspector & viewport authoring drawer for `AssetKind::DestructibleMesh`: **Exploded View** slider, **Paint Anchor Support** brush/volume box, **Generate Fracture** button invoking `KiteCooker`/library backend, **Test Impact** click-to-blast preview, and default-off M24 debug overlay **`ShowDestructionConnectivity`** (visualizing `Anchor` nodes in blue, intact edges in green, strained edges in amber/red).
- **`DestructionCooker` (`KTPK` v2) & `AssetLinter` Rules (`K001`–`K004`):**
  - **`K001` — Uncooked or Stale `.fracbin`:** Flags `DestructibleMesh` missing its sibling `.fracbin` or older than the source mesh.
  - **`K002` — Convex Hull Vertex Budget Exceeded:** Flags any chunk hull exceeding `24` vertices.
  - **`K003` — Missing Anchor Support:** Flags grounded-mode destructibles with `0` authored `Anchor` chunks (entire wall would fall on first touch).
  - **`K004` — Unassigned Interior Material Slot:** Flags fracture assets missing a valid interior cut-face `MaterialSlot`.
