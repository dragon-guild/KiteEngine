# Milestone 66 — Modular Vehicle, Mechanical Powertrain & In-Game Contraption System Architecture

- **Milestone:** `M66` (`Phase 95.0`–`95.4`)
- **Status:** Planned (`0/20` checkpoints — `5` Release Waves / `10` Batches `M66-A0`..`M66-E1` / `20` Atomic Checkpoints `M66-A0.1`..`M66-E1.2`, covering `20` Canonical Requirements `C66-01`..`C66-20`; **Waves 1–4 Core Modular Assembly, Powertrain & In-Game Crafting**, **Wave 5 Ecosystem Couplings & Garage Showcase**).
- **Plan:** [`PLAN.md`](PLAN.md)
- **Prerequisites:**
  - `M21` / `M25` (`AssetKind::Prefab`, `SectionedBinaryWriter`/`Reader` `KTDC`, `PropertyReflection` / `TypeDescriptor`, `PluginServices` SoA batch C-ABI)
  - `M27` / `M29D` (`ScenePhysicsBridge`, Jolt 5.2 `CompoundCollider3D`, [`JointComponents.hpp`](../../../Engine/Scene/include/Kite/JointComponents.hpp), lock-free `PhysicsContactCollector`, LWC `KITE_PHYSICS_DOUBLE_PRECISION`, `SDK::PhysicsServiceId = 4`)
  - `M32` / `M62` (`WindField`, `Plugins/Weather` `kWeatherStateInterfaceV1` surface wetness and snow)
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
2. **Cross-Machine Part Transplanting:** Removing an engine + gearbox + driveshaft from a 4x4 truck and bolting the exact same modules onto a marine boat propeller, a winch rig, a stationary electric generator, or a DIY 3-, 6-, or 8-wheel contraption.
3. **In-Game Contraption Crafting & Serialization:** Snapping loose physical parts together via typed sockets, validating clearances and driveshaft angles live, driving immediately, and saving/spawning the resulting DIY build as a reusable blueprint.

```mermaid
flowchart TD
    BLP["AssetKind::VehicleBlueprint (.kiteasset / KTDC VBLP)"] --> PV["Plugins/Vehicle v2.0 (Vehicle.kiteplugin)"]
    M65["M65 POD Schema + ComponentTypeHandle + Phase DAG"] --> PV
    CB["ContraptionBuilder (Snap / Clearance / Wire)"] <-->|"kVehicleAssemblyInterfaceV1"| BUS["SDK::PluginBusService (10)"]
    BUS <--> PV
    PV --> PTS["PowertrainSolver (Sub-Stepped 1D Rotational DAG)"]
    PTS --> WHL["WheelModule (1..32 Swept Suspension + Combined Slip)"]
    PTS --> ACT["MechanicalActuator (Propeller / Winch / Hinge / Generator)"]
    PV <-->|"StructSize-tiered C-ABI"| PHY["SDK::PhysicsService (4) v2 (Compound / Cast / Joint / Impact)"]
    PV <--> EP["SDK::EditorPanelService (12) — GarageStudioPanel"]
    PV <--> VT["SDK::EditorViewportToolService (8) — SocketEditMode"]
    BUS <--> SCR["ScriptableEntity (ABI v5 via M65 QueryPluginContract<VehicleAssemblyInterfaceV1>)"]
    PV -. "Wave 5" .-> ECO["M61 Audio / M39 VFX / M49 Terrain Ruts / M48 Water / M63 16B Net"]
```

### Hard Architecture Constraints
1. **`100%` SDK-Native Plugin (`Level4_Plugins`):** `Plugins/Vehicle` (`Vehicle.kiteplugin`) includes only public `PluginSDK` headers — zero `<Jolt/...>`, `<entt/...>`, `<imgui.h>`, or private `Engine/*` header inclusions (`python scripts/check_architecture.py` `0` violations).
2. **ABI & SDK Stability + M65 Platform Reuse:** Preserves `KITE_SCRIPT_ABI_VERSION == 5` and `SDK::Version == 1` (additive `StructSize`-tiered appends to [`Physics.hpp`](../../../Engine/PluginSDK/include/Kite/SDK/Physics.hpp) and [`WorldPluginContracts.hpp`](../../../Engine/PluginSDK/include/Kite/Contracts/WorldPluginContracts.hpp)). Reuses `M65` `ComponentSchemaDescPOD` (eliminating bespoke text codecs, `EntityUUID` remap loops, and manual Inspectors for flat config components), `O(1)` `ComponentTypeHandle` / `GetComponentBucketView`, topological `Phase::FixedControls` ordering (`Weather -> Water -> Vehicle`), and `ScriptableEntity::QueryPluginContract<T>()` (zero vehicle-specific wrapper bloat in `ScriptableEntity.hpp`).
3. **Zero Steady-State Heap Allocations:** `UpdateBatch`, sub-stepped `PowertrainSolver`, batched suspension casts, tire force evaluation, and `ControlBus` routing perform `0` heap allocations during `Phase::FixedControls`.
4. **Single-Body Rigid Compound Stability:** Rigidly bolted structural and mechanical modules merge into **one** dynamic compound Jolt body on the `VehicleAssembly` root rather than chaining `FixedJoint3D` constraints (eliminating high-speed solver compliance jitter while preserving exact parallel-axis mass, Center-of-Mass shift, and inertia tensor updates). Real Jolt joints (`HingeJoint3D`, `SliderJoint3D`, `SixDOFJoint3D`) are reserved strictly for true articulated degrees of freedom (trailers, cranes, turrets, folding frames).
5. **Legacy Compatibility & TU Modularity:** Losslessly migrates `chassis-v1` / `wheel-v1` scenes (including [`SampleVehicle.kitescene`](../../../Plugins/Vehicle/Content/Scenes/SampleVehicle.kitescene)). Every `.cpp` translation unit stays `<= 1,000` lines, and all viewport debug overlays default to `false`.

---

## 2. Core Subsystems & Data Contracts

All fixed-layout modular vehicle components (`ModularPart`, `PowerSource`, `Clutch`, `Gearbox`, `Driveshaft`, `Differential`, `WheelModule`, `MechanicalActuator`, `ControlSeat`, `ResourceTank`) declare **M65 `ComponentSchemaDescPOD` tables** (`KITE_SDK_FIELD`) to receive automatic `.kitescene`/Prefab serialization, `EntityUUID` remapping, Undo-safe Matte Graphite Inspectors, and M63 `Replicated` property metadata. Intra-plugin sibling lookups resolve exclusively through cached **M65 `ComponentTypeHandle` / `GetComponentBucketView`** handles rather than string `GetComponent`.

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
- **Default-Off M24 Debug Overlays:** `ShowVehicleSockets`, `ShowPowertrainFlow` (color-coded torque/RPM lines along driveshafts and axles), and `ShowSuspensionAndSlip` (spring compression, contact normals, and friction circle telemetry).

### 3.4 `VehicleCooker`, `AssetLinter` (`D001`–`D004`) & Headless CLI (`Tools/KiteCooker`)
- **`VehicleCooker` & `CookGraphBuilder`:** Compiles `.kiteasset` `VehicleBlueprint` assets into `KTDC VBLP` chunks inside `KTPK` v2 packages while tracking referenced part `Prefab`s, audio `SoundCue`s, and VFX presets transitively.
- **Headless CLI (`KiteCooker vehicle-inspect <blueprint_or_scene>`):** Prints aggregated assembly mass, computed CoM, socket adjacency table, powertrain DAG traversal, theoretical gear speed table, and validation diagnostics.
- **`AssetLinter` Rules (`D001`–`D004`):** *(Uses the `D` prefix for Drivetrain/Vehicle to avoid colliding with M39 VFX `V001`–`V004`.)*
  - `D001` *(Error)*: `VehicleBlueprint` or `VehicleAssembly` referencing a missing part `Prefab`, unknown `SocketId`, or incompatible socket category/gender/tier.
  - `D002` *(Error)*: Out-of-range physical parameters (non-positive mass, wheel radius, rotational inertia, non-monotonic torque–RPM curve, or `NaN`/`Inf` values).
  - `D003` *(Warning)*: Orphaned `PowerSource`, driven `WheelModule`, or `MechanicalActuator` with disconnected `ShaftPort` or missing `ResourceTank` fuel/battery supply.
  - `D004` *(Warning)*: `Driveshaft` rest gimbal angle or length exceeding mechanical limits, or wheel suspension travel intersecting the parent assembly collider.

---

## 4. Wave 5 Ecosystem Couplings & DIY Contraption Garage Showcase

- **M61 Audio & M39 VFX Couplings:** Drives continuous RPM + throttle-load `SoundCue` modulation, shift/clutch/bolt/ratchet/shear-off one-shots, `SurfaceAudioTable` rolling and tire-slip squeal beds, exhaust smoke/backfire emitters, and wheel dust/mud/spark VFX scaled by contact impulse and surface tag.
- **M49 Terrain Ruts & M48 Amphibious Water Couplings:** Publishes `TerrainDeformEventV1` (`Kind = WheelTrack` / `MudSink`) proportional to wheel normal load and slip on deformable clipmap terrain; connects per-part hull buoyancy volumes to M48 multi-pontoon buoyancy and `MechanicalActuator::MarinePropeller` thrust + `WaterWakeMap` wake stamps.
- **M63 Multiplayer Vehicle Replication:** Replicates an entire 40-part DIY contraption via **1** server-authoritative `AssemblyRoot` `NetworkTransformComponent`, a compact **`16 B`** quantized dynamic state packet (`Throttle`, `Steer`, `Brake`, `Gear`, `EngineRPM`, bit-packed wheel compression/slip), M65-reflected `Replicated` metadata for sparse config properties, and reliable delta RPCs for runtime attach/detach/breakoff (`0` redundant per-part transform traffic for rigidly bolted modules), with owning-driver client prediction/reconciliation.
- **DIY Contraption Garage Showcase:** Interactive workshop sandbox scene containing a loose-parts rack (I4, V8, and Electric motors; 5-speed manual and automatic gearboxes; telescoping driveshafts; open and locked differentials; street and mud tires; marine propeller; winch drum; stationary generator), a pre-assembled 4x4 pickup, an amphibious boat hull, and an in-game crafting script using `QueryPluginContract<VehicleAssemblyInterfaceV1>()` to demonstrate live part swapping across land vehicles, boats, and stationary machines.
