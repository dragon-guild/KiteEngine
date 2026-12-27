# Milestone 68 — Precision Multibody Physics, Industrial Joints, Simultaneous Articulations & Strict Determinism Architecture

- **Milestone:** `M68` (`Phase 97.0`–`97.4`)
- **Status:** Obsolete (not scheduled — kept for archival reference; `0/20` checkpoints — `5` Release Waves / `10` Batches `M68-A0`..`M68-E1` / `20` Atomic Checkpoints `M68-A0.1`..`M68-E1.2`, covering `20` Canonical Requirements `C68-01`..`C68-20`; **Waves 1–4 Build-Time CMake Simulation Gate (`KITE_PHYSICS_ENABLE_SIMULATION=OFF` Zero-Code/Zero-Branch Default vs `ON`), Industrial Joints & Opt-In Force Sensors, Simultaneous `Block-LDL^T` & Featherstone Articulation Solvers, Opt-In Cross-Platform IEEE-754 Determinism (`KITE_PHYSICS_STRICT_FP=OFF/ON`), and Editor Load Tester / Headless Fast-Sim Gym**, **Wave 5 Heavy Machinery, Robotics & Helicopter Sling-Load Showcase**).
- **Plan:** [`PLAN.md`](PLAN.md)
- **Prerequisites:**
  - Root [`CMakeLists.txt`](../../../CMakeLists.txt) & [`Engine/Physics/CMakeLists.txt`](../../../Engine/Physics/CMakeLists.txt) (`KITE_PHYSICS_ENABLE_SIMULATION=OFF` default, `KITE_PHYSICS_STRICT_FP=OFF` default, `KITE_PHYSICS_DOUBLE_PRECISION=OFF`)
  - `M22` ([`SimulationScale.hpp`](../../../Engine/PluginSDK/include/Kite/SDK/SimulationScale.hpp) `SDK::SimulationTier` distance/significance scaling) and [`Project.hpp`](../../../Engine/Project/include/Kite/Project.hpp) (`ProjectPhysicsSettings` simulation profiles)
  - `M25` ([`PropertyReflection.hpp`](../../../Engine/SceneData/include/Kite/PropertyReflection.hpp) `TypeDescriptor`, `ReflectedPropertyDrawer`, `SceneTransactionHistory`)
  - `M27` / `M29D` ([`PhysicsScene.hpp`](../../../Engine/Physics/include/Kite/PhysicsScene.hpp), [`PhysicsHandles.hpp`](../../../Engine/Physics/include/Kite/PhysicsHandles.hpp), [`JointComponents.hpp`](../../../Engine/Scene/include/Kite/JointComponents.hpp), [`ScenePhysicsBridge.cpp`](../../../Engine/Scene/src/ScenePhysicsBridge.cpp), lock-free `PhysicsContactCollector`, `KITE_PHYSICS_DOUBLE_PRECISION`, `KITE_PHYSICS_DETERMINISTIC`, `JPH::StateRecorder`)
  - `M40` / `M56` (`Editor/UI` Matte Graphite & Warm Amber inspectors and viewport overlays)
  - `M49` (`TerrainDeformCS` real-time excavation and deformation coupling)
  - `M63` (`KiteRuntime --headless` execution loop)
  - `M65` ([`Plugin Architecture 2.0`](../MILESTONE_65_PLUGIN_ARCHITECTURE_2_0/ARCHITECTURE.md) — `ComponentSchemaDescPOD`, `O(1)` `ComponentTypeHandle`, `QueryPluginContract<T>()`, `SDK::ComponentType` lifecycle hooks)
  - `M66` / `M67` ([`Modular Vehicles & Tracked Contraptions`](../MILESTONE_66_MODULAR_VEHICLE_AND_CONTRAPTION_SYSTEM/ARCHITECTURE.md) and [`Aerodynamics & Flight Systems`](../MILESTONE_67_AERODYNAMICS_AND_FLIGHT_SYSTEMS/ARCHITECTURE.md) — tracked chassis, hydraulic machinery, and rotary-wing helicopters for `10,000:1` sling-load coupling)

---

## 1. Motivation, Engineering Gap Audit (UNIGINE Engine 3 / Robotics Parity) & System Data Flow

While `M66` and `M67` isolate rigid vehicle frames (single compound bodies), drivetrain shafts (sub-stepped 1D `PowertrainSolver`), tank tracks (multi-span sweeps), and aircraft aerodynamics (strip/BEMT solvers), **engineering-grade articulated mechanisms** — excavators, cranes, industrial 6-DOF robot arms, gear trains, rack-and-pinion actuators, and helicopter sling loads — expose **four concrete gaps** in the current `Engine/Physics` stack:

1. **Unexposed Industrial Constraints, Physical SI Springs & Force/Torque Sensors:** [`PhysicsConstraints.cpp`](../../../Engine/Physics/src/PhysicsConstraints.cpp) exposes only 6 basic joints, hardcodes `JPH::ESpringMode::FrequencyAndDamping` with symmetric motor limits, leaves Jolt 5.2's built-in [`GearConstraint.h`](../../../ThirdParty/JoltPhysics/Jolt/Physics/Constraints/GearConstraint.h), [`RackAndPinionConstraint.h`](../../../ThirdParty/JoltPhysics/Jolt/Physics/Constraints/RackAndPinionConstraint.h), [`PulleyConstraint.h`](../../../ThirdParty/JoltPhysics/Jolt/Physics/Constraints/PulleyConstraint.h), [`PathConstraint.h`](../../../ThirdParty/JoltPhysics/Jolt/Physics/Constraints/PathConstraint.h), and linear `Mimic` coupling unexposed, and discards Lagrange multipliers (`GetTotalLambda*`) after break checks instead of publishing real-time SI reaction forces (`N`) and torques (`N·m`).
2. **Sequential Impulse Compliance at Extreme Mass Ratios (`1,000:1`–`10,000:1`):** Iterative PGS/TGS spreads constraint impulses sequentially, causing multi-link chains to stretch like elastic cords when a `5,000 kg` slung payload hangs from `1 kg` cable links or when heavy robotic payloads deflect serial joints.
3. **Whole-Engine Determinism Leaks Outside Jolt:** `Plugins/*`, `Engine/Scene`, and `KiteScripts` lack enforced FMA contraction disabling (`/fp:precise` / `-ffp-contract=off`), worker-thread `MXCSR` canonicalization, CRT-independent deterministic transcendentals, tick-quantized async collider commits, and plugin solver state snapshots for `SHA-256` verification.
4. **Interactive Viewport Load Testing & Unlocked Headless Fast-Sim Gym:** `KiteEditor` lacks an interactive mouse spring grabber displaying live `N` / `N·m` loads, and `KiteRuntime --headless` lacks a `240`–`1000 Hz` fast-forward runner (`10x`–`500x` real-time) with trajectory/sensor export.

```mermaid
flowchart TD
    CMAKE["Build-Time CMake Gate: KITE_PHYSICS_ENABLE_SIMULATION (OFF Default | ON)<br/>+ KITE_PHYSICS_STRICT_FP (OFF Default | ON) + KITE_PHYSICS_DOUBLE_PRECISION"] --> BRG["ScenePhysicsBridge"]
    ECS["JointComponents (6 Core + 5 Industrial + SI Springs)"] --> BRG
    ART["ArticulationGroupComponent (Enabled + M22 SimulationTier Auto-LOD)"] --> BRG
    BRG -->|"#if KITE_PHYSICS_SIMULATION_ENABLED == 0<br/>(0 Branches / 0 Solver TUs)"| JOLT["Jolt 5.2 BroadPhase / NarrowPhase + Industrial Constraints"]
    BRG -->|"#if KITE_PHYSICS_SIMULATION_ENABLED == 1<br/>(+ Runtime Profile & M22 Tier)"| SIM["PhysicsSimultaneousSolver (fp64 Block-LDLT + Joint Substeps)"]
    BRG -->|"#if KITE_PHYSICS_SIMULATION_ENABLED == 1<br/>(+ Runtime Profile & M22 Tier)"| ABA["Featherstone ABA Tree Solver (fp64 Exact 0m Separation)"]
    SIM <--> JOLT
    ABA <--> JOLT
    DET["DeterministicMath + MXCSR Guard + Tick-Quantized Async + SHA-256"] -->|"KITE_PHYSICS_STRICT_FP / StrictDeterministicMode"| BRG
    DET -->|"KITE_PHYSICS_STRICT_FP / StrictDeterministicMode"| PLG["Plugins (M65 SaveSimulationState / RestoreSimulationState)"]
    BRG -->|"KITE_PHYSICS_SIMULATION_ENABLED == 1"| TEL["Force/Torque Telemetry (N / N·m) + PhysicsService v3"]
    TEL --> ED["Editor Load Tester (Shift+RMB Grabber + ShowJointForcesAndLimits)"]
    TEL --> GYM["KiteRuntime --headless --sim-hz=240..1000 --sim-trace"]
```

### Non-Negotiable AI Implementation Invariants
1. **Strict Jolt Header Isolation:** `<Jolt/...>` never leaves `Engine/Physics` or `Engine/PhysicsDebug` (`python scripts/check_architecture.py` `0` violations).
2. **Header & TU Size Hygiene (`<= 1,000` Lines):** Split constraint and articulation declarations out of [`PhysicsScene.hpp`](../../../Engine/Physics/include/Kite/PhysicsScene.hpp) (`1,025`L -> `<= 850`L) into `Engine/Physics/include/Kite/PhysicsConstraints.hpp` and `Engine/Physics/include/Kite/PhysicsArticulation.hpp`. Place new implementations inside `PhysicsIndustrialConstraints.cpp`, `PhysicsSimultaneousSolver.cpp`, and `PhysicsDeterminism.cpp` (every file `<= 1,000` lines).
3. **ABI & Scene Compatibility:** Preserves `KITE_SCRIPT_ABI_VERSION == 5` and `SDK::Version == 1` (`kPhysicsServiceV3Size`, `kComponentTypeV3Size`). Existing M27 `.kitescene` / Prefab joint YAML defaults (`JointSpringMode::FrequencyAndDamping`) remain 100% backward-compatible.
4. **Zero Steady-State Heap Allocations:** Joint substepping, `Block-LDL^T` / Featherstone ABA factorizations (allocated strictly from `TrackedTempAllocator`), and post-step force/torque telemetry drains perform `0` heap allocations per step.
5. **Bit-Exact `SHA-256` Determinism Invariant:** Under `KITE_PHYSICS_ENABLE_SIMULATION=ON`, `KITE_PHYSICS_STRICT_FP=ON`, and `StrictDeterministicMode = true`, identical initial scenes and input streams MUST produce bit-identical `SHA-256` full-world digests across `1` vs `8+` `enkiTS` worker threads and across midpoint `SaveDeterministicSnapshot` -> `RestoreDeterministicSnapshot` rollbacks.
6. **Build-Matrix Qualification:** M68 targets must compile and pass across both `-DKITE_PHYSICS_ENABLE_SIMULATION=OFF` (default game build) and `-DKITE_PHYSICS_ENABLE_SIMULATION=ON`, including `KITE_PHYSICS_DOUBLE_PRECISION=OFF/ON` and `KITE_PHYSICS_STRICT_FP=OFF/ON` (with simultaneous/Featherstone linear algebra always executing in `double` internally when compiled `ON`).
7. **Compile-Time Zero-Overhead CMake Gate (`KITE_PHYSICS_ENABLE_SIMULATION=OFF` Default) & Cross-Build ABI Parity:** When `KITE_PHYSICS_ENABLE_SIMULATION=OFF` (the default for standard game Engine builds), [`Engine/Physics/CMakeLists.txt`](../../../Engine/Physics/CMakeLists.txt) **omits** `PhysicsSimultaneousSolver.cpp` and `PhysicsDeterminism.cpp` from compilation, defines `KITE_PHYSICS_SIMULATION_ENABLED=0` across `KitePhysics`/`KiteScene`/`KiteEditor`/`KiteRuntime`, and strips articulation island scans, `Block-LDL^T`/`FeatherstoneABA` passes, non-breakable `GetTotalLambda*` sensor loops, `MXCSR`/tick-fence determinism hooks, Editor Load Tester, and `--sim-hz` gym loops at compile time (`#if KITE_PHYSICS_SIMULATION_ENABLED`) — yielding **true `0`-instruction / `0`-branch / `0`-byte overhead** in game builds. `SDK::PhysicsService` v3 (`kPhysicsServiceV3Size`), `SDK::ComponentType` (`kComponentTypeV3Size`), `ScriptableEntity` (`KITE_SCRIPT_ABI_VERSION == 5`), and M25-reflected `ArticulationGroupComponent` / `JointComponents` keep **identical struct sizes and exported symbol signatures** across both `OFF` and `ON` builds: in `OFF` builds, scenes containing `ArticulationGroupComponent` load without YAML errors and fall back to standard Jolt sequential constraints (one-time startup `KITE_LOG_WARN`), while force/telemetry queries inline-return zeroed structs / `SDK::PhysicsStatus::Unsupported`.

---

## 2. Core Subsystems & Exact Data Contracts

### 2.0 Build-Time CMake Toggles (`KITE_PHYSICS_ENABLE_SIMULATION`) & Runtime M22 Scaling
Precision multibody simulation is gated primarily at **CMake build time** (for true dead-code elimination and zero binary/branch bloat in standard games), with an optional secondary runtime profile & M22 distance LOD active only in `ON` builds:

1. **Primary Gate — Build-Time CMake Options ([`CMakeLists.txt`](../../../CMakeLists.txt) & [`Engine/Physics/CMakeLists.txt`](../../../Engine/Physics/CMakeLists.txt)):**
   - `option(KITE_PHYSICS_ENABLE_SIMULATION "Compile precision multibody simulation solvers (Block-LDLT, Featherstone ABA), joint force telemetry, Load Tester, and fast-sim gym (OFF for zero-overhead game builds)" OFF)` -> propagates `KITE_PHYSICS_SIMULATION_ENABLED=0/1` to `KitePhysics`, `KiteScene`, `KiteEditor`, and `KiteRuntime`.
   - `option(KITE_PHYSICS_STRICT_FP "Enforce cross-platform IEEE-754 strict FP (/fp:precise, -ffp-contract=off) across Engine & Plugins for bit-exact determinism" OFF)` -> gates `cmake/KiteDeterminism.cmake`.
   - `option(KITE_PHYSICS_DOUBLE_PRECISION "Build Jolt Physics with 64-bit world coordinates (DOUBLE_PRECISION)" OFF)` (existing M29D option; active M68 articulation solvers always solve internally in `double` when `KITE_PHYSICS_ENABLE_SIMULATION=ON`).

| Build Preset | CMake Flags | Compiled TUs & Codegen | Intended Use Case |
| :--- | :--- | :--- | :--- |
| **Standard / Arcade Game** *(Default)* | `-DKITE_PHYSICS_ENABLE_SIMULATION=OFF -DKITE_PHYSICS_STRICT_FP=OFF -DKITE_PHYSICS_DOUBLE_PRECISION=OFF` | `0` simulation TUs, `0` runtime branches, full AVX2/FMA codegen (`KITE_RUNTIME_PLUGIN_GRAPH` can also exclude unused plugins like `Plugins/Vehicle`) | Action, platformer, mobile/low-spec & standard 3D games |
| **Large Open-World Game** | `-DKITE_PHYSICS_ENABLE_SIMULATION=OFF -DKITE_PHYSICS_DOUBLE_PRECISION=ON` | `fp64` LWC world coordinates with `0` multibody simulation bloat | Open-world games needing large maps without robotics/machinery solvers |
| **Machinery / Vehicle / Flight Sim** | `-DKITE_PHYSICS_ENABLE_SIMULATION=ON -DKITE_PHYSICS_STRICT_FP=OFF` | Compiles `Block-LDL^T`, `FeatherstoneABA`, `N`/`N·m` telemetry & Load Tester; preserves native FMA/SIMD speed | Construction sims, cranes, heavy vehicles & flight sims |
| **Engineering / Robotics / Lockstep** | `-DKITE_PHYSICS_ENABLE_SIMULATION=ON -DKITE_PHYSICS_STRICT_FP=ON -DKITE_PHYSICS_DOUBLE_PRECISION=ON` | Full `fp64` LWC + `Block-LDL^T`/`ABA` + cross-CPU bit-exact IEEE-754 `SHA-256` determinism & `--headless --sim-hz=240..1000` gym | Digital twins, robotics training, lockstep replays & verification |

2. **Secondary Runtime Profile & M22 Distance Auto-LOD *(Active Only When `KITE_PHYSICS_ENABLE_SIMULATION=ON`)*:**
   - **Project & Runtime `PhysicsSimulationProfile` ([`Project.hpp`](../../../Engine/Project/include/Kite/Project.hpp) `ProjectPhysicsSettings`, `Config/Physics.yaml`, Editor Project Settings UI & `--sim-profile` CLI):** Lets `ON` builds switch live between `ArcadeFast = 0`, `StandardGame = 1` *(default)*, `PrecisionSimulation = 2`, `StrictDeterministicSim = 3`, and `Custom = 4` (`EnablePrecisionArticulations`, `EnableJointForceTelemetry`, `StrictDeterministicMode`) without recreating rigid bodies or leaking constraints.
   - **Per-Entity Runtime Toggles & M22 `SDK::SimulationTier` Distance Auto-LOD ([`SimulationScale.hpp`](../../../Engine/PluginSDK/include/Kite/SDK/SimulationScale.hpp)):** `ArticulationGroupComponent` carries `bool Enabled = true` and `bool AutoDowngradeBySimulationTier = true` (`Full`: configured `SimultaneousDirect` `1..16` substeps / `FeatherstoneABA`; `Near`: clamps `JointSubsteps <= 2`; `Far`/`Dormant` or `Enabled = false`: seamless in-place Jolt `SequentialDefault` / sleep fallback).

### 2.1 Industrial Mechanical Joints, Physical SI Springs, Asymmetric Drives & Force/Torque Sensors
- **Extended `JointCommonSettings` ([`JointComponents.hpp`](../../../Engine/Scene/include/Kite/JointComponents.hpp)):**
  - Solver Controls: `ConstraintPriority` (`uint32_t` — deterministic ordering tie-breaker per [`Constraint.h`](../../../ThirdParty/JoltPhysics/Jolt/Physics/Constraints/Constraint.h)), `VelocityStepsOverride` (`uint8_t`, `0..255`), `PositionStepsOverride` (`uint8_t`, `0..255`).
  - Transient SI Reaction Telemetry: `CurrentReactionForceN` (`glm::vec3`), `CurrentReactionTorqueNm` (`glm::vec3`), `CurrentMotorEffort` (`float`), and per-joint opt-in `AlwaysMeasureForces` (`bool = false`) derived after each step from accumulated Lagrange impulses. Under `#if !KITE_PHYSICS_SIMULATION_ENABLED`, the non-breakable telemetry loop is compiled out completely (breakable joints still run). Under `KITE_PHYSICS_SIMULATION_ENABLED == 1`, post-step drain runs on all joints only when `EnableJointForceTelemetry == true` (or `AlwaysMeasureForces == true`); otherwise `GetTotalLambda*` runs strictly on breakable joints (`BreakForce > 0 || BreakTorque > 0`):

$$\mathbf{F}_{\text{joint}} = \frac{\boldsymbol{\lambda}_{\text{pos}}}{\Delta t}, \qquad \boldsymbol{\tau}_{\text{joint}} = \frac{\boldsymbol{\lambda}_{\text{rot}}}{\Delta t}$$

- **Dual Spring Modes & Asymmetric Drives:**
  - Add `JointSpringMode`: `FrequencyAndDamping = 0` (normalized mass-independent Hz / damping ratio, default) vs `StiffnessAndDamping = 1` (physical SI `N/m` or `N·m/rad` mapped directly to [`SpringSettings.h`](../../../ThirdParty/JoltPhysics/Jolt/Physics/Constraints/SpringSettings.h)).
  - Expose asymmetric `[MinMotorForce, MaxMotorForce]` and `[MinMotorTorque, MaxMotorTorque]` ([`MotorSettings.h`](../../../ThirdParty/JoltPhysics/Jolt/Physics/Constraints/MotorSettings.h)) for hydraulic cylinders (different push vs pull force) and industrial servos, plus full 6-axis `SixDOFJoint3D` servo drives.
- **5 New M25-Reflected Industrial Joint Components:**
  1. `GearJoint3D` — wraps [`GearConstraint.h`](../../../ThirdParty/JoltPhysics/Jolt/Physics/Constraints/GearConstraint.h) ($\omega_1 + r\,\omega_2 = 0$ across two `HingeJoint3D` axles).
  2. `RackAndPinionJoint3D` — wraps [`RackAndPinionConstraint.h`](../../../ThirdParty/JoltPhysics/Jolt/Physics/Constraints/RackAndPinionConstraint.h) (couples a rotating `HingeJoint3D` pinion to a translating `SliderJoint3D` rack).
  3. `PulleyJoint3D` — wraps [`PulleyConstraint.h`](../../../ThirdParty/JoltPhysics/Jolt/Physics/Constraints/PulleyConstraint.h) ($|\mathbf{x}_A - \mathbf{f}_A| + r|\mathbf{x}_B - \mathbf{f}_B| \le L_{\text{total}}$ with mechanical advantage ratio $r$).
  4. `PathJoint3D` — wraps [`PathConstraint.h`](../../../ThirdParty/JoltPhysics/Jolt/Physics/Constraints/PathConstraint.h) (3D Hermite spline / `kite.spline` rail constraint with tangent orientation and motor drive).
  5. `MimicJoint3D` — custom `JPH::TwoBodyConstraint` subclass `KiteMimicConstraint` enforcing linear coordinate coupling $q_B - k\,q_A - q_0 = 0$ with optional `SpringSettings` compliance across any `Hinge`/`Slider` pair (e.g., synchronized robotic gripper fingers driven by one actuator).

### 2.2 Substepped Simultaneous `Block-LDL^T` Solver & Featherstone Articulations (`ArticulationGroupComponent`)
Entities connected under an `ArticulationGroupComponent` opt into precision solving while unrelated world debris keeps Jolt's fast default Sequential Impulse solver:

- **Mode 1 — `SimultaneousDirect` (Closed-Loop Linkages & Extreme Mass-Ratio Chains):**
  - Runs `1`–`16` internal **Joint Substeps** ($\Delta t_{\text{sub}} = \Delta t / N_{\text{sub}}$) per collision step using `TrackedTempAllocator` scratch buffers.
  - Re-evaluates exact constraint Jacobians $\mathbf{J}(\mathbf{q})$ each substep, assembles the SPD/regularized system in **`double` (`fp64`)**:

$$\left(\mathbf{J}\mathbf{M}^{-1}\mathbf{J}^\top + \tilde{\mathbf{C}}\right)\boldsymbol{\lambda} = -\mathbf{J}\mathbf{v} - \frac{\boldsymbol{\beta}}{\Delta t_{\text{sub}}}$$

  - Factorizes all coupled equality rows simultaneously via sparse **Block Cholesky $LDL^\top$** (with a projected PGS boundary pass for active inequality limits/friction), achieving **`< 0.1 mm`** stretch across `10,000 : 1` mass-ratio cables and closed 4-bar hydraulic linkages.
- **Mode 2 — `FeatherstoneABA` (Reduced-Coordinate Serial Robotics Trees):**
  - Implements an $O(N)$ `fp64` **Articulated Body Algorithm** with implicit diagonal joint stiffness/damping ($M + \Delta t D + \Delta t^2 K$) for `1`–`32`-DOF serial robotic trees, guaranteeing **exact `0.0 m` joint separation** and exchanging bidirectional contact impulses with Jolt's narrowphase manifolds.

### 2.3 Cross-Platform IEEE-754 Bit-Exact Determinism & Full-World `SHA-256` State Snapshot
- **`cmake/KiteDeterminism.cmake` (gated by `KITE_PHYSICS_STRICT_FP`, default `OFF`):** When `KITE_PHYSICS_STRICT_FP=ON` (enabled in `KiteM68DeterminismTests`, lockstep builds, and engineering verification), applies `/fp:precise /fp:except-` (MSVC) and `-ffp-contract=off -fno-fast-math` (Clang/GCC) across all simulation modules (`Core`, `Physics`, `Scene`, `Animation`, `Navigation`, `Network`, and `Plugins/*`). When `OFF`, game builds retain full native FMA/SIMD throughput. At runtime, `StrictDeterministicMode` gates `enkiTS` worker-thread `MXCSR` canonicalization (`FE_TONEAREST`, `FTZ=0`, `DAZ=0`).
- **`Engine/Core/include/Kite/DeterministicMath.hpp`:** Provides CRT-independent minimax polynomial math (`DetMath::Sin`, `Cos`, `SinCos`, `ATan2`, `ASin`, `ACos`, `Exp`, `Pow`, `<= 1.5 ULP`) replacing platform-divergent `libm` calls inside simulation solvers.
- **Tick-Quantized Async Commits & Plugin State Hooks:** Defers async heightfield/streaming collider commits (such as `PumpAsyncStaticHeightFieldPatches` in [`PhysicsSceneCore.cpp`](../../../Engine/Physics/src/PhysicsSceneCore.cpp#L133)) to deterministic `TickIndex` fences when `StrictDeterministicMode = true`. Appends optional `SaveSimulationState` / `RestoreSimulationState` hooks onto `SDK::ComponentType` (`kComponentTypeV3Size`, preserving `SDK::Version == 1`), unified behind `Scene::SaveDeterministicSnapshot`, `Scene::RestoreDeterministicSnapshot`, and `Scene::ComputeSimulationStateHashSHA256()`.

### 2.4 `SDK::PhysicsService` v3, `ScriptableEntity` (`ABI v5`), Editor Load Tester & Headless Fast-Sim Gym
- **`SDK::PhysicsService` v3 (`kPhysicsServiceV3Size` in [`Physics.hpp`](../../../Engine/PluginSDK/include/Kite/SDK/Physics.hpp)):** Adds `SetSimulationProfile`, `CreateIndustrialJoint`, `SetJointMotorTarget`, `GetJointTelemetryPOD`, and `SetArticulationGroupDesc`. Struct layout is identical across `OFF`/`ON` builds; when `KITE_PHYSICS_SIMULATION_ENABLED == 0`, simulation-only calls inline-return `SDK::PhysicsStatus::Unsupported` / zeroed telemetry.
- **Non-Virtual `ABI v5` `ScriptableEntity` Helpers:** Adds `SetPhysicsSimulationProfile`, `SetArticulationGroupEnabled`, `GetJointReactionForce`, `GetJointReactionTorque`, `GetJointMotorEffort`, `SetHingeMotorTarget`, `SetSliderMotorTarget`, `SetSixDOFMotorTarget`, and `GetSimulationStateHash` (same ABI signature in `OFF`/`ON`; zeroed no-op stubs when `OFF`).
- **Editor Project Settings, Viewport Load Tester & Overlay:** Adds a **Project Settings -> Physics** `PhysicsSimulationProfile` dropdown (with `Custom` per-flag toggles for `EnablePrecisionArticulations`, `EnableJointForceTelemetry`, `StrictDeterministicMode`). Under `#if KITE_PHYSICS_SIMULATION_ENABLED`, adds an interactive `Shift + Right-Drag` compliance spring grabber during Play/Simulate mode displaying live applied load (`N`), joint torque (`N·m`), and `% Break Threshold` gauges, plus default-off M24 debug overlay `ShowJointForcesAndLimits`.
- **Headless Fast-Sim Gym CLI (`KiteRuntime`):** Under `#if KITE_PHYSICS_SIMULATION_ENABLED`, adds `--sim-profile=<arcade|standard|precision|deterministic>` and `--headless --sim-steps=<N> --sim-hz=<240..1000> --sim-trace=<path>` running unlocked faster-than-real-time simulation (`10x`–`500x` wall speed), exporting CSV/JSONL pose and joint-sensor traces, and emitting `SIM_STATE_SHA256=<hex>`.

### 2.5 `AssetLinter` (`J001`–`J004`) & Headless CLI (`KiteCooker physics-verify`)
- **`KiteCooker physics-verify <scene> --ticks 600 --threads 1,8`:** Runs repeated deterministic simulation passes, checks midpoint snapshot rollback parity, verifies `SHA-256` equality across thread counts, and prints joint stretch/force summaries.
- **`AssetLinter` Rules (`J001`–`J004`):**
  - `J001` *(Error)*: Industrial joint (`Gear`, `RackAndPinion`, `Pulley`, `Path`, `Mimic`) missing required target joint/entity references, zero gear/pulley ratio, or invalid spline reference.
  - `J002` *(Error)*: Invalid physical SI spring stiffness/damping (`< 0` or `NaN`/`Inf`) or inverted asymmetric motor bounds (`Min > Max`).
  - `J003` *(Warning)*: Connected rigid-body mass ratio `> 100:1` running on default sequential impulses without an `ArticulationGroupComponent`.
  - `J004` *(Warning)*: Missing explicit unique `ConstraintPriority` values on interacting joints when `StrictDeterministicMode = true`.

---

## 3. Wave 5 Precision Machinery, Robotics & Helicopter Sling-Load Showcase

Author a dedicated engineering validation scene (both interactive in `KiteEditor` and runnable via `KiteRuntime --headless --sim-hz=240`) uniting `M66`, `M67`, and `M68`:

1. **Tracked Hydraulic Excavator:** Combines an M66 tracked chassis with closed-loop boom/stick/bucket cylinders (`StiffnessAndDamping` SI hydraulics, asymmetric force limits, live kN load gauges) excavating M49 deformable terrain.
2. **6-DOF Industrial Robot Arm:** Uses `FeatherstoneABA` with a `MimicJoint3D` parallel gripper picking and placing a `1,000 kg` payload with `< 0.05 mm` steady-state repeatability.
3. **Clockwork Gear, Rack-and-Pinion & Pulley Test Bench:** Demonstrates physical ratio coupling and block-and-tackle mechanical advantage verified against analytical torque balance.
4. **M67 Helicopter `5,000 kg` Multi-Link Sling-Load:** Suspends a `5,000 kg` cargo block beneath an M67 rotorcraft using `1 kg` articulated cable links solved under `SimultaneousDirect` (`5,000:1` mass ratio, `< 0.1 mm` link stretch).
