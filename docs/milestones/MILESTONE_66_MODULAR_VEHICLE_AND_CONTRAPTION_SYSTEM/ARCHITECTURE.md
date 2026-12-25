# Milestone 66 — Modular Vehicle, Mechanical Powertrain & In-Game Contraption System Architecture

- **Milestone:** `M66` (`Phase 95.0`–`95.5`)
- **Status:** Completed & Verified (`24/24` checkpoints — `6` Release Waves / `12` Batches `M66-A0`..`M66-F1` / `24` Atomic Checkpoints `M66-A0.1`..`M66-F1.2`, covering `24` Canonical Requirements `C66-01`..`C66-24`; interactive `KiteEditor` GUI walkthrough `NOT RUN`; see [`M66_VEHICLE_SCORECARD.md`](../../reviews/M66_VEHICLE_SCORECARD.md) · [`M66_CLOSURE_REPORT.md`](../../reviews/M66_CLOSURE_REPORT.md)).
- **Plan:** [`PLAN.md`](PLAN.md)
- **Prerequisites:**
  - `M21` / `M25` (`AssetKind::Prefab`, `SectionedBinaryWriter`/`Reader` `KTDC`, `PropertyReflection` / `TypeDescriptor`, `PluginServices` SoA batch C-ABI)
  - `M27` / `M29D` (`ScenePhysicsBridge`, Jolt 5.2 `CompoundCollider3D`, [`JointComponents.hpp`](../../../Engine/Scene/include/Kite/JointComponents.hpp), lock-free `PhysicsContactCollector`, LWC `KITE_PHYSICS_DOUBLE_PRECISION`, `SDK::PhysicsServiceId = 4`)
  - `M32` / `M62` (`WindField`, `Plugins/Weather` `kWeatherStateInterfaceV1` surface wetness and snow)
  - `M35` / `M45` (`SDK::ProceduralGeometryServiceId = 7` `UpsertInstancedBatch` 64-byte GPU-instanced batches and `FoliageBendStampPOD` in [`ProceduralGeometry.hpp`](../../../Engine/PluginSDK/include/Kite/SDK/ProceduralGeometry.hpp))
  - `M39` (GPU VFX exhaust, dust, mud, and sparks)
  - `M41` (`SDK::EditorPanelServiceId = 12` Activity Rail, `SDK::EditorViewportToolServiceId = 8` exclusive viewport modes, and existing [`Plugins/Vehicle`](../../../Plugins/Vehicle/README.md) foundation)
  - `M48` (`Plugins/Water` multi-pontoon buoyancy and `WaterWakeMap` wake stamps)
  - `M49` (`kTerrainDeformEventTopic` `WheelTrack` / `MudSink` real-time terrain deformation)
  - `M61` (`SoundCue`, `AudioBusGraph`, `SurfaceAudioTable`)
  - `M63` (`Engine/Network`, `NetworkIdentityComponent`, `NetworkTransformComponent`, typed RPCs)
  - `M65` ([`Plugin Architecture 2.0`](../MILESTONE_65_PLUGIN_ARCHITECTURE_2_0/ARCHITECTURE.md) — `SDK::ComponentSchemaDescPOD` opt-in POD reflection, `O(1)` `ComponentTypeHandle` & `GetComponentBucketView`, deterministic topological `FixedControls` ordering `Weather -> Water -> Vehicle`, and `ScriptableEntity::QueryPluginContract<T>` / `PublishPluginEvent<T>`)

---

## 1. Motivation, Gap Analysis & System Data Flow

The existing [`Plugins/Vehicle`](../../../Plugins/Vehicle/README.md) foundation ([`VehicleComponents.hpp`](../../../Plugins/Vehicle/Runtime/include/KiteVehicle/VehicleComponents.hpp)) defines a fixed single-chassis layout (`VehicleChassis` + `WheelEntities[4]`) with telemetry placeholders and no active Jolt constraints. Neither that fixed foundation nor a monolithic `JPH::VehicleConstraint` wrapper can satisfy three core modular gameplay requirements:

1. **Arbitrary Runtime Detach & Reassembly:** Unbolting or crashing off an individual bumper, wheel hub, engine block, gearbox, or fuel tank and reattaching it dynamically without solver explosion or stale body handles.
2. **Cross-Machine Part Transplanting:** Removing an engine + gearbox + driveshaft from a 4x4 truck and bolting the exact same modules onto a marine boat propeller, a tracked tank/bulldozer or half-track, a winch rig, a stationary electric generator, or a DIY 3-, 6-, or 8-wheel contraption.
3. **In-Game Contraption Crafting & Serialization:** Snapping loose physical parts together via typed sockets, validating clearances and driveshaft angles live, driving immediately, and saving/spawning the resulting DIY build as a reusable blueprint.

```mermaid
flowchart TD
    BLP["AssetKind::VehicleBlueprint (.kiteasset / KTDC VBLP)"] --> PV["Plugins/Vehicle v2.0 (Vehicle.kiteplugin)"]
    M65["M65 POD Schema + ComponentTypeHandle + Phase DAG"] --> PV
    CB["ContraptionBuilder (Snap / Clearance / Wire)"] <-->|"kVehicleAssemblyInterfaceV1"| BUS["SDK::PluginBusService (10)"]
    BUS <--> PV
    PV --> PTS["PowertrainSolver (Sub-Stepped 1D Rotational DAG)"]
    PTS --> WHL["WheelModule (1..32 Swept Suspension + Combined Slip)"]
    PTS --> TRK["TrackBeltModule (Multi-Span Sweeps + Catenary Sag + 3D Track Shoes)"]
    PTS --> ACT["MechanicalActuator (Propeller / Winch / Hinge / Generator)"]
    TRK <-->|"UpsertInstancedBatch"| PGS["SDK::ProceduralGeometryService (7)"]
    PV <-->|"StructSize-tiered C-ABI"| PHY["SDK::PhysicsService (4) v2 (Compound / Cast / Joint / Impact)"]
    PV <--> EP["SDK::EditorPanelService (12) — GarageStudioPanel"]
    PV <--> VT["SDK::EditorViewportToolService (8) — SocketEditMode"]
    BUS <--> SCR["ScriptableEntity (ABI v5 via M65 QueryPluginContract<VehicleAssemblyInterfaceV1>)"]
    PV -. "Wave 6" .-> ECO["M61 Audio / M39 VFX / M49 Terrain Ruts / M48 Water / M63 16B Net"]
```

### Hard Architecture Constraints
1. **`100%` SDK-Native Plugin (`Level4_Plugins`):** `Plugins/Vehicle` (`Vehicle.kiteplugin`) includes only public `PluginSDK` headers — zero `<Jolt/...>`, `<entt/...>`, `<imgui.h>`, or private `Engine/*` header inclusions (`python scripts/check_architecture.py` `0` violations).
2. **ABI & SDK Stability + M65 Platform Reuse:** Preserves `KITE_SCRIPT_ABI_VERSION == 5` and `SDK::Version == 1` (additive `StructSize`-tiered appends to [`Physics.hpp`](../../../Engine/PluginSDK/include/Kite/SDK/Physics.hpp) and [`WorldPluginContracts.hpp`](../../../Engine/PluginSDK/include/Kite/Contracts/WorldPluginContracts.hpp)). Reuses `M65` `ComponentSchemaDescPOD` (eliminating bespoke text codecs, `EntityUUID` remap loops, and manual Inspectors for flat config components), `O(1)` `ComponentTypeHandle` / `GetComponentBucketView`, topological `Phase::FixedControls` ordering (`Weather -> Water -> Vehicle`), and `ScriptableEntity::QueryPluginContract<T>()` (zero vehicle-specific wrapper bloat in `ScriptableEntity.hpp`).
3. **Zero Steady-State Heap Allocations:** `UpdateBatch`, sub-stepped `PowertrainSolver`, batched suspension casts, tire force evaluation, and `ControlBus` routing perform `0` heap allocations during `Phase::FixedControls`.
4. **Single-Body Rigid Compound Stability:** Rigidly bolted structural and mechanical modules merge into **one** dynamic compound Jolt body on the `VehicleAssembly` root rather than chaining `FixedJoint3D` constraints (eliminating high-speed solver compliance jitter while preserving exact parallel-axis mass, Center-of-Mass shift, and inertia tensor updates). Real Jolt joints (`HingeJoint3D`, `SliderJoint3D`, `SixDOFJoint3D`) are reserved strictly for true articulated degrees of freedom (trailers, cranes, turrets, folding frames).
5. **Legacy Compatibility & TU Modularity:** Losslessly migrates `chassis-v1` / `wheel-v1` scenes (including [`SampleVehicle.kitescene`](../../../Plugins/Vehicle/Content/Scenes/SampleVehicle.kitescene)). Every `.cpp` translation unit stays `<= 1,000` lines, and all viewport debug overlays default to `false`.

---

## 2. Core Subsystems & Data Contracts

All fixed-layout modular vehicle components (`ModularPart`, `PowerSource`, `Clutch`, `Gearbox`, `Driveshaft`, `Differential`, `CrossDriveGearbox`, `WheelModule`, `TrackBeltModule`, `MechanicalActuator`, `ControlSeat`, `ResourceTank`) declare **M65 `ComponentSchemaDescPOD` tables** (`KITE_SDK_FIELD`) to receive automatic `.kitescene`/Prefab serialization, `EntityUUID` remapping, Undo-safe Matte Graphite Inspectors, and M63 `Replicated` property metadata. Intra-plugin sibling lookups resolve exclusively through cached **M65 `ComponentTypeHandle` / `GetComponentBucketView`** handles rather than string `GetComponent`.

### 2.1 `AssetKind::VehicleBlueprint` (`.kiteasset` -> `KTDC VBLP`) & Typed `MountSocket` Schema
Add `AssetType::VehicleBlueprint` ([`AssetTypes.hpp`](../../../Engine/Asset/include/Kite/AssetTypes.hpp)) and `AssetKind::VehicleBlueprint` ([`AssetDSL.hpp`](../../../Engine/Asset/include/Kite/AssetDSL.hpp)):

- **Text-First Schema & Binary Cook:** Human- and AI-editable `Kite::BlockText` DSL compiled into sectioned binary `KTDC VBLP` payloads containing `PART` (prefab references + local poses), `SOCK` (socket bindings), `SHFT` (driveshaft/mechanical links), `WIRE` (control/electric bus links), and `PIPE` (fluid connections) sub-chunks for `KTPK` v2 strict VFS packages.
- **`MountSocketDef`:**
  - `SocketId`: stable FNV-1a hash + authored string name.
  - `SocketCategory`: `StructuralBolt`, `ShaftPort`, `WheelHub`, `FluidPipe`, `ElectricWire`, `ControlWire`.
  - `Gender`: `Male`, `Female`, `Bidirectional`.
  - `SizeTier`: `Small`, `Standard`, `Heavy`.
  - Local transform: `Offset[3]`, `RotationWxyz[4]`.
  - Mechanical limits: `BreakImpulseThreshold` (N·s) and `MaxShaftAngleDeg` (for `ShaftPort`).

### 2.2 `SDK::PhysicsService` v2 ([`Physics.hpp`](../../../Engine/PluginSDK/include/Kite/SDK/Physics.hpp))
Extend `SDK::PhysicsService` additively via a `StructSize`-tiered append (`kPhysicsServiceV2Size`), keeping all v1 callers untouched:

- `RebuildDynamicCompoundBody(user, owner, entity, subShapes, subShapeCount, massDesc)` — mutates runtime compound sub-shapes and applies exact aggregated `Mass`, `CenterOfMassOffset[3]`, and principal inertia tensor on the assembly root.
- `SetBodyAssemblyCollisionGroup(user, owner, entity, assemblyGroupId, subPartIndex)` — prevents self-collision between an assembly's compound hull, articulated limbs, and swept wheels while preserving world and inter-vehicle collisions.
- `CreateDynamicJoint` / `DestroyDynamicJoint` — POD `Hinge`, `Slider`, and `SixDOF` joint lifecycle for articulated contraption sub-assemblies (trailers, cranes, powered hinges, winches).
- `DrainAssemblyImpactEvents(user, owner, sceneId, outEvents, maxEvents, outCount)` — zero-alloc drain of high-impulse contact hits tagged with `SubShapeIndex` so localized crashes shear off specific bolted modules (bumpers, wheels, exposed engines).
- `BatchWheelCast(user, owner, sceneId, requests, results, count)` — batched ray/sphere suspension casts eliminating per-wheel C-ABI call overhead.

### 2.3 Modular Structural Assembly (`kite.vehicle/VehicleAssembly` & `kite.vehicle/ModularPart`)
- **Loose Part State:** Standalone entity with its own `RigidBody3D (Dynamic)` + `CollisionShape3D`, pickable, pushable, and throwable in the world.
- **Bolted State:** Attaching a `ModularPart` to a `VehicleAssembly` suspends its standalone rigid body, registers its collider shape(s) under a tracked `SubShapeIndex` on the root compound body, and recomputes exact composite mass properties from the part local transforms $\mathbf{p}_i$ and rotations $\mathbf{R}_i$:

$$M = \sum_i m_i, \qquad \mathbf{c} = \frac{1}{M}\sum_i m_i \mathbf{p}_i, \qquad \mathbf{d}_i = \mathbf{p}_i - \mathbf{c}$$

$$\mathbf{I} = \sum_i \left( \mathbf{R}_i \mathbf{I}_i \mathbf{R}_i^\top + m_i \left[ (\mathbf{d}_i^\top \mathbf{d}_i)\mathbf{E} - \mathbf{d}_i \mathbf{d}_i^\top \right] \right)$$

- **Runtime Detach & Shear-Off:** Unbolting a part or exceeding `BreakImpulseThreshold` removes its sub-shape, runs a graph connected-component split to separate any unsupported downstream branch into its own loose entity or sub-assembly, rebuilds the remaining assembly's CoM and inertia tensor, and restores standalone `RigidBody3D` simulation initialized with rigid-body release velocity:

$$\mathbf{v}_{\text{part}} = \mathbf{v}_{\text{root}} + \boldsymbol{\omega}_{\text{root}} \times (\mathbf{x}_{\text{part}} - \mathbf{x}_{\text{CoM}})$$

### 2.4 Sub-Stepped 1D Mechanical Powertrain Graph (`PowertrainSolver`)
- **Fixed-Tick Sub-Stepped Solver:** Runs inside `Phase::FixedControls` (ordered deterministically after `Plugins/Weather` and `Plugins/Water` via M65 topological DAG) at `4`–`8` internal sub-steps ($\Delta t_{\text{sub}} = \Delta t_{\text{fixed}} / N_{\text{sub}}$) with `0` heap allocations over topologically sorted `ShaftPort` nodes carrying `(TorqueNm, AngularVelRadSec, ReflectedInertiaKgM2)`. Node pointers are cached on topology change (zero `GetComponent` calls per sub-step). Implicit damping and compliance couplings keep low-inertia shafts numerically stable and cycle-safe (supporting dual-engine parallel combines and locked 4x4 drivetrain loops without `NaN` divergence).
- **Dual Realism Policy (`PowertrainRealismMode`):**
  - `ArcadeAssist`: auto-clutch modulation, anti-stall idle assist, and optional auto-shift.
  - `FullMechanical`: manual clutch bite-point slip, engine stall on overload, starter cranking, over-rev wear, and driveshaft torsional shear.
- **Modular Powertrain Components:**
  - `kite.vehicle/PowerSource`: Internal Combustion Engine (piecewise torque–RPM curve, idle governor, engine braking friction, flywheel inertia $I_e$, thermal load, `Fuel` consumption) and Electric Motor (constant-torque / constant-power curve, bidirectional reverse, regenerative braking charging `ElectricCharge`).
  - `kite.vehicle/Clutch`: viscous/Coulomb lock-up clutch with bite-point curve, max torque capacity, and thermal slip fade.
  - `kite.vehicle/Gearbox`: configurable forward/reverse gear ratio array $r_k$, final drive ratio, shift latency window, and neutral decoupling ($r = 0$).
  - `kite.vehicle/Driveshaft`: dynamic 3D telescoping cardan shaft linking any two `ShaftPort` sockets across arbitrary part offsets; updates visual shaft stretch, spin angle, and U-joint yoke angles each frame, and triggers mechanical shear disconnect if deflection exceeds `MaxShaftAngleDeg` or torque exceeds `MaxTorqueNm`.
  - `kite.vehicle/Differential`: `Open` (equal torque split), `LimitedSlip` (bias ratio + preload), `Locked` (common $\omega$ via torsional compliance), and `TransferCase` (high/low range + front/rear disconnect).
- **Cross-Device Non-Wheel Consumers (`kite.vehicle/MechanicalActuator`):**
  - `MarinePropeller` / `AirThruster`: quadratic fluid/air drag torque and thrust ($\tau_{\text{drag}} \propto \omega |\omega|$, $F_{\text{thrust}} \propto \omega |\omega|$).
  - `WinchDrum`: spools a distance constraint and pulls load force $F = \tau / R_{\text{drum}}$.
  - `RotaryJointMotor`: drives a dynamic `Hinge` / `SixDOF` joint for cranes, turrets, or articulated doors.
  - `ElectricGenerator`: converts shaft mechanical power $P = \tau \omega \eta$ into `ElectricCharge` for hybrid vehicles or stationary camp rigs.

### 2.5 Arbitrary $N$-Wheel Suspension, Combined-Slip Tire Model & Control/Resource Bus
- **`kite.vehicle/WheelModule`:** Supports `1`–`32` wheels per assembly (motorcycles, 3-wheelers, 4x4 trucks, 6x6/8x8 haulers, trailers). Dispatches `BatchWheelCast` (`SphereCast` preferred, `CastRay` fast tier) driving a spring + asymmetric bump/rebound damper + progressive bump-stop + paired-axle anti-roll bar.
- **Combined-Slip Tire Solver:** Brush / Pacejka-lite friction ellipse enforcing $\sqrt{F_x^2 + F_y^2} \le \mu F_z$ with first-order low-speed relaxation length and static-stiction hold clamping so parked contraptions remain stationary on inclines without creep. Effective grip $\mu$ scales from Jolt `SurfaceTagId` and M62 `kWeatherStateInterfaceV1` wetness/snow state.
- **`kite.vehicle/ControlSeat` & `kite.vehicle/ResourceTank`:** Routes `Throttle`, `Brake`, `Steer`, `Handbrake`, `Clutch`, `GearShift`, and `AuxChannel[0..7]` across connected parts. Computes CoM-relative **Ackermann & multi-axle steering ratios** automatically (front axles steer positive, rear steerable axles counter-steer proportional to longitudinal lever arm $z_i - z_{\text{CoM}}$, or differential torque/brake bias for skid-steer builds).

### 2.6 Tracked Vehicles, Multi-Span Ground Contact, Catenary Sag & 3D Track Shoes
Tracked vehicles (tanks, bulldozers, excavators, half-tracks, and modular triangular track-pods) live **inside `Plugins/Vehicle`** (isolated in `VehicleTrackSolver.cpp` and `VehicleTrackVisuals.cpp`, each `<= 1,000`L/TU) so they share `VehicleAssembly`, `PowertrainSolver`, `ContraptionBuilder`, and `VehicleBlueprint` with zero cross-DLL overhead:

- **`kite.vehicle/CrossDriveGearbox` (Double-Differential Tank Steering Unit):** Receives longitudinal drive angular velocity $\omega_{\text{drive}}$ from `Gearbox` plus steering input velocity $\omega_{\text{steer}}$ to output coupled left/right sprocket shafts:

$$\omega_L = \omega_{\text{drive}} + \omega_{\text{steer}}, \qquad \omega_R = \omega_{\text{drive}} - \omega_{\text{steer}}$$

  Enables gear-dependent turning radii under throttle and true neutral-gear in-place **Pivot Turns** ($\omega_{\text{drive}} = 0 \implies \omega_L = -\omega_R$), while remaining compatible with DIY twin-clutch/brake skid-steer rigs.
- **`kite.vehicle/TrackBeltModule` (Coupled Multi-Span Contact & Grouser Traction):**
  - Binds a `DriveSprocket`, `IdlerWheel`, optional `ReturnRollers`, and `2`–`12` suspended `RoadWheels` per track loop into one 1D coupled belt ($v_{\text{track}} = \omega_{\text{sprocket}} R_{\text{sprocket}}$, reflected belt + wheel inertia $I_{\text{track}}$) — avoiding unstable 80+-link Jolt rigid-body chains.
  - Combines per-road-wheel `BatchWheelCast` suspension queries with inter-wheel **Mid-Span & Approach/Departure Segment Sweeps** (`Idler -> RoadWheel[0]`, `RoadWheel[i] -> RoadWheel[i+1]`, `RoadWheel[N-1] -> Sprocket`). Obstacles protruding between road wheels deflect the span upward and transfer belt-tension normal forces $T$ to adjacent axles (preventing terrain poke-through), while angled front approach spans generate authentic climbing force against vertical steps, trenches, and rubble.
  - Models low ground-pressure footprints ($p = F_z / A_{\text{pad}}$ for mud/sand mobility) with **anisotropic steel/rubber grouser friction** (high longitudinal traction for climbing and controlled lateral slip during pivot/skid turns).
- **2D Tangent-Hull, Dynamic Catenary Sag & Impact Detracking (`VehicleTrackVisuals.cpp`):**
  - Solves circle-to-circle outer bitangents across deflected wheel centers and mid-span obstacle apexes in the local track plane $(Y, Z)$ in `O(N_wheels)` CPU time (`0` heap allocations).
  - Converts slack length $\Delta L = \max(0, L_{\text{total}} - L_{\text{tight}})$ along upper return spans into a **Catenary Sag** curve modulated by a damped vertical-jerk spring oscillator for realistic upper-track whip during braking and rough bumps.
  - **Impact Detracking:** High-impulse hits on sprockets, idlers, or shoes reported by `DrainAssemblyImpactEvents` open the closed hull into a detached ground-draped ribbon (`IsDetracked = true`), zeroing drive traction on that side until repaired/re-tensioned.
- **Pinned-to-Ground 3D Track Shoes (`SDK::ProceduralGeometryService`):**
  - Advances arc-length phase $s(t) = \left(\int v_{\text{track}}\,dt\right) \bmod L_{\text{total}}$ and places `32`–`128` 3D track-shoe instances spaced by shoe pitch $p = L_{\text{total}} / N_{\text{shoes}}$, oriented chord-to-chord from pin $s_k$ to $s_{k+1}$.
  - Submits compact 64-byte transforms via `ProceduralGeometryService::UpsertInstancedBatch`, keeping bottom grounded shoes visually stationary on terrain while road wheels roll over them.
- **Toggleable Fidelity & M22 `SDK::SimulationTier` Auto-LOD:** Assemblies automatically scale `PowertrainSolver` sub-steps (`4–8` at `SimulationTier::Full` -> `2` at `Near` -> sleeping/kinematic at `Far`/`Dormant`) and downgrade `TrackBeltModule` mid-span sweeps plus 3D track-shoe instancing at distance or under `PhysicsSimulationProfile::ArcadeFast`, keeping background traffic and arcade games free of simulation bottlenecks.

---

## 3. In-Game Contraption Builder, `PluginBus`, Script Contract Access, Editor Studio & Tooling

### 3.1 `ContraptionBuilder` & `PluginBus` Contract ([`WorldPluginContracts.hpp`](../../../Engine/PluginSDK/include/Kite/Contracts/WorldPluginContracts.hpp))
- **`kVehicleAssemblyInterfaceV1 = "kite.vehicle.assembly/v1"`** & **`kVehicleTopologyChangedTopic = "world.vehicle.topology_changed"`**.
- Finds nearest compatible open `MountSocket` within snap range (matching `SocketCategory`, compatible `Gender`, and `SizeTier`), checks OBB/sphere placement clearance against existing parts and world geometry, validates `Driveshaft` telescopic length and rest gimbal angle, emits ghost preview transform + structured validity reason enum, executes atomic attach/detach/wire edits, and serializes runtime DIY builds to/from `VehicleBlueprint` text/binary payloads.

### 3.2 Zero-Engine-Bloat Script Access via M65 `QueryPluginContract<T>` (`ABI v5`)
Gameplay scripts in `KiteScripts.dll` consume `VehicleAssemblyInterfaceV1` and `kVehicleTopologyChangedTopic` directly through **M65's generic `ScriptableEntity::QueryPluginContract<VehicleAssemblyInterfaceV1>()` / `PublishPluginEvent<T>()`** bridge with **zero** vehicle-specific wrapper methods added to `Engine/Scene/include/Kite/ScriptableEntity.hpp`:

- Discovery & Validation: `FindNearestCompatibleSocket`, `ValidatePartPlacement`.
- Structural & Mechanical Editing: `AttachModularPart`, `DetachModularPart`, `ConnectMechanicalPort`, `DisconnectMechanicalPort`.
- Driving & Telemetry: `SetVehicleControlInput`, `GetVehicleAssemblyTelemetry`.
- Blueprint Persistence: `SaveContraptionBlueprint`, `SpawnContraptionBlueprint`.

### 3.3 Editor Studio & Viewport Authoring (`Plugins/Vehicle/Editor`)
- **Activity Rail Drawer (`"kite.vehicle/GarageStudioPanel"`):** Supersedes `"kite.vehicle/TelemetryPanel"` (preserving the old ID as an alias) with Powertrain Topology Inspector, Torque/HP curve readout, live CoM and front/rear weight-distribution summary, per-node RPM/Torque/Slip bars, and 1-click Blueprint spawn/reset bench. Standard per-component property fields are drawn automatically by M65's reflected Matte Graphite Inspector.
- **Exclusive Viewport Mode (`"kite.vehicle/SocketEditMode"`):** Built via `SDK::EditorViewportToolServiceId = 8` for interactively dragging and rotating 3D `MountSocket` gizmos on modular part prefabs with coalesced Undo/Redo.
- **Default-Off M24 Debug Overlays:** `ShowVehicleSockets`, `ShowPowertrainFlow` (color-coded torque/RPM lines along driveshafts and axles), `ShowSuspensionAndSlip` (spring compression, contact normals, and friction circle telemetry), and `ShowTrackHullAndSag` (bitangent hull, mid-span contact points, catenary slack, and belt tension).

### 3.4 `VehicleCooker`, `AssetLinter` (`D001`–`D005`) & Headless CLI (`Tools/KiteCooker`)
- **`VehicleCooker` & `CookGraphBuilder`:** Compiles `.kiteasset` `VehicleBlueprint` assets into `KTDC VBLP` chunks inside `KTPK` v2 packages while tracking referenced part `Prefab`s, audio `SoundCue`s, and VFX presets transitively.
- **Headless CLI (`KiteCooker vehicle-inspect <blueprint_or_scene>`):** Prints aggregated assembly mass, computed CoM, socket adjacency table, powertrain DAG traversal, theoretical gear speed table, and validation diagnostics.
- **`AssetLinter` Rules (`D001`–`D005`):** *(Uses the `D` prefix for Drivetrain/Vehicle to avoid colliding with M39 VFX `V001`–`V004`.)*
  - `D001` *(Error)*: `VehicleBlueprint` or `VehicleAssembly` referencing a missing part `Prefab`, unknown `SocketId`, or incompatible socket category/gender/tier.
  - `D002` *(Error)*: Out-of-range physical parameters (non-positive mass, wheel radius, rotational inertia, non-monotonic torque–RPM curve, or `NaN`/`Inf` values).
  - `D003` *(Warning)*: Orphaned `PowerSource`, driven `WheelModule`, or `MechanicalActuator` with disconnected `ShaftPort` or missing `ResourceTank` fuel/battery supply.
  - `D004` *(Warning)*: `Driveshaft` rest gimbal angle or length exceeding mechanical limits, or wheel suspension travel intersecting the parent assembly collider.
  - `D005` *(Error)*: `TrackBeltModule` missing a valid `DriveSprocket` or minimum wheel loop (`< 2` wheels), non-positive shoe pitch / missing shoe mesh reference, or belt length shorter than minimum tight rest perimeter.

---

## 4. Wave 6 Ecosystem Couplings & DIY Contraption Garage Showcase

- **M61 Audio & M39 VFX Couplings:** Drives continuous RPM + throttle-load `SoundCue` modulation, shift/clutch/bolt/ratchet/shear-off one-shots, `SurfaceAudioTable` rolling and tire-slip squeal beds, shoe-pass frequency modulation ($f_{\text{shoe}} = |v_{\text{track}}| / p$) for metallic tank-track clatter and pivot-turn sprocket squeal, exhaust smoke/backfire emitters, and wheel/track rooster-tail dust, mud, and spark VFX scaled by contact impulse and surface tag.
- **M49 Terrain Ruts, M45 Foliage & M48 Amphibious Water Couplings:** Publishes `TerrainDeformEventV1` (`Kind = WheelTrack` / `MudSink`) proportional to wheel normal load and slip (plus wide-pad track ruts and deep shear trenches during neutral pivot turns) on deformable clipmap terrain, emits continuous `FoliageBendStampPOD` grass-crushing footprints along tracked contact patches, and connects per-part hull buoyancy volumes to M48 multi-pontoon buoyancy and `MechanicalActuator::MarinePropeller` thrust + `WaterWakeMap` wake stamps.
- **M63 Multiplayer Vehicle Replication:** Replicates an entire 40-part DIY contraption via **1** server-authoritative `AssemblyRoot` `NetworkTransformComponent`, a compact **`16 B`** quantized dynamic state packet (`Throttle`, `Steer`, `Brake`, `Gear`, `EngineRPM`, bit-packed wheel compression/slip or sprocket phase/angular velocity and `IsDetracked` flags), M65-reflected `Replicated` metadata for sparse config properties, and reliable delta RPCs for runtime attach/detach/breakoff (`0` redundant per-part transform traffic for rigidly bolted modules), with owning-driver client prediction/reconciliation.
- **DIY Contraption Garage Showcase:** Interactive workshop sandbox scene containing a loose-parts rack (I4, V8, and Electric motors; 5-speed manual, automatic, and `CrossDriveGearbox` steering units; telescoping driveshafts; open and locked differentials; street and mud tires; `TrackBeltModule` assemblies; marine propeller; winch drum; stationary generator), a pre-assembled 4x4 pickup, a modular **Tracked Tank / Half-Track** rig, an amphibious boat hull, and an in-game crafting script using `QueryPluginContract<VehicleAssemblyInterfaceV1>()` to demonstrate live part swapping across wheeled vehicles, tracked rigs, boats, and stationary machines.
