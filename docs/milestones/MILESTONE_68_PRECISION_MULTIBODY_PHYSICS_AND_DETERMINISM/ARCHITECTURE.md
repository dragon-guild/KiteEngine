# Milestone 68 — Precision Multibody Physics, Industrial Joints, Simultaneous Articulations & Strict Determinism Architecture

- **Milestone:** `M68` (`Phase 97.0`–`97.4`)
- **Status:** Planned (`0/20` checkpoints — `5` Release Waves / `10` Batches `M68-A0`..`M68-E1` / `20` Atomic Checkpoints `M68-A0.1`..`M68-E1.2`, covering `20` Canonical Requirements `C68-01`..`C68-20`; **Waves 1–4 Industrial Joints & Force Sensors, Simultaneous `Block-LDL^T` & Featherstone Articulation Solvers, Cross-Platform IEEE-754 Bit-Exact Determinism, and Editor Load Tester / Headless Fast-Sim Gym**, **Wave 5 Heavy Machinery, Robotics & Helicopter Sling-Load Showcase**).
- **Plan:** [`PLAN.md`](PLAN.md)
- **Prerequisites:**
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
    ECS["JointComponents (6 Core + 5 Industrial + SI Springs)"] --> BRG["ScenePhysicsBridge"]
    ART["ArticulationGroupComponent (SimultaneousDirect / FeatherstoneABA)"] --> BRG
    BRG --> JOLT["Jolt 5.2 BroadPhase / NarrowPhase + Industrial Constraints"]
    BRG --> SIM["PhysicsSimultaneousSolver (fp64 Block-LDLT + Joint Substeps)"]
    BRG --> ABA["Featherstone ABA Tree Solver (fp64 Exact 0m Separation)"]
    SIM <--> JOLT
    ABA <--> JOLT
    DET["DeterministicMath + MXCSR Guard + Tick-Quantized Async + SHA-256"] --> BRG
    DET --> PLG["Plugins (M65 SaveSimulationState / RestoreSimulationState)"]
    BRG --> TEL["Force/Torque Telemetry (N / N·m) + PhysicsService v3"]
    TEL --> ED["Editor Load Tester (Shift+RMB Grabber + ShowJointForcesAndLimits)"]
    TEL --> GYM["KiteRuntime --headless --sim-hz=240..1000 --sim-trace"]
```

### Non-Negotiable AI Implementation Invariants
1. **Strict Jolt Header Isolation:** `<Jolt/...>` never leaves `Engine/Physics` or `Engine/PhysicsDebug` (`python scripts/check_architecture.py` `0` violations).
2. **Header & TU Size Hygiene (`<= 1,000` Lines):** Split constraint and articulation declarations out of [`PhysicsScene.hpp`](../../../Engine/Physics/include/Kite/PhysicsScene.hpp) (`1,025`L -> `<= 850`L) into `Engine/Physics/include/Kite/PhysicsConstraints.hpp` and `Engine/Physics/include/Kite/PhysicsArticulation.hpp`. Place new implementations inside `PhysicsIndustrialConstraints.cpp`, `PhysicsSimultaneousSolver.cpp`, and `PhysicsDeterminism.cpp` (every file `<= 1,000` lines).
3. **ABI & Scene Compatibility:** Preserves `KITE_SCRIPT_ABI_VERSION == 5` and `SDK::Version == 1` (`kPhysicsServiceV3Size`, `kComponentTypeV3Size`). Existing M27 `.kitescene` / Prefab joint YAML defaults (`JointSpringMode::FrequencyAndDamping`) remain 100% backward-compatible.
4. **Zero Steady-State Heap Allocations:** Joint substepping, `Block-LDL^T` / Featherstone ABA factorizations (allocated strictly from `TrackedTempAllocator`), and post-step force/torque telemetry drains perform `0` heap allocations per step.
5. **Bit-Exact `SHA-256` Determinism Invariant:** Under `StrictDeterministicMode = true`, identical initial scenes and input streams MUST produce bit-identical `SHA-256` full-world digests across `1` vs `8+` `enkiTS` worker threads and across midpoint `SaveDeterministicSnapshot` -> `RestoreDeterministicSnapshot` rollbacks.
6. **Dual-Precision Qualification:** Every M68 joint, solver, and test target must compile and pass under both `KITE_PHYSICS_DOUBLE_PRECISION=OFF` and `KITE_PHYSICS_DOUBLE_PRECISION=ON` (with simultaneous/Featherstone linear algebra always executing in `double` internally).

---

## 2. Core Subsystems & Exact Data Contracts

### 2.1 Industrial Mechanical Joints, Physical SI Springs, Asymmetric Drives & Force/Torque Sensors
- **Extended `JointCommonSettings` ([`JointComponents.hpp`](../../../Engine/Scene/include/Kite/JointComponents.hpp)):**
  - Solver Controls: `ConstraintPriority` (`uint32_t` — deterministic ordering tie-breaker per [`Constraint.h`](../../../ThirdParty/JoltPhysics/Jolt/Physics/Constraints/Constraint.h)), `VelocityStepsOverride` (`uint8_t`, `0..255`), `PositionStepsOverride` (`uint8_t`, `0..255`).
  - Transient SI Reaction Telemetry: `CurrentReactionForceN` (`glm::vec3`), `CurrentReactionTorqueNm` (`glm::vec3`), `CurrentMotorEffort` (`float`) derived after each step from accumulated Lagrange impulses:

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
- **`cmake/KiteDeterminism.cmake`:** Applies `/fp:precise /fp:except-` (MSVC) and `-ffp-contract=off -fno-fast-math` (Clang/GCC) across all simulation modules (`Core`, `Physics`, `Scene`, `Animation`, `Navigation`, `Network`, and `Plugins/*`), paired with `enkiTS` worker-thread `MXCSR` canonicalization (`FE_TONEAREST`, `FTZ=0`, `DAZ=0`).
- **`Engine/Core/include/Kite/DeterministicMath.hpp`:** Provides CRT-independent minimax polynomial math (`DetMath::Sin`, `Cos`, `SinCos`, `ATan2`, `ASin`, `ACos`, `Exp`, `Pow`, `<= 1.5 ULP`) replacing platform-divergent `libm` calls inside simulation solvers.
- **Tick-Quantized Async Commits & Plugin State Hooks:** Defers async heightfield/streaming collider commits (such as `PumpAsyncStaticHeightFieldPatches` in [`PhysicsSceneCore.cpp`](../../../Engine/Physics/src/PhysicsSceneCore.cpp#L133)) to deterministic `TickIndex` fences when `StrictDeterministicMode = true`. Appends optional `SaveSimulationState` / `RestoreSimulationState` hooks onto `SDK::ComponentType` (`kComponentTypeV3Size`, preserving `SDK::Version == 1`), unified behind `Scene::SaveDeterministicSnapshot`, `Scene::RestoreDeterministicSnapshot`, and `Scene::ComputeSimulationStateHashSHA256()`.

### 2.4 `SDK::PhysicsService` v3, `ScriptableEntity` (`ABI v5`), Editor Load Tester & Headless Fast-Sim Gym
- **`SDK::PhysicsService` v3 (`kPhysicsServiceV3Size` in [`Physics.hpp`](../../../Engine/PluginSDK/include/Kite/SDK/Physics.hpp)):** Adds `CreateIndustrialJoint`, `SetJointMotorTarget`, `GetJointTelemetryPOD`, and `SetArticulationGroupDesc`.
- **Non-Virtual `ABI v5` `ScriptableEntity` Helpers:** Adds `GetJointReactionForce`, `GetJointReactionTorque`, `GetJointMotorEffort`, `SetHingeMotorTarget`, `SetSliderMotorTarget`, `SetSixDOFMotorTarget`, and `GetSimulationStateHash`.
- **Editor Viewport Load Tester & Overlay:** Adds an interactive `Shift + Right-Drag` compliance spring grabber during Play/Simulate mode displaying live applied load (`N`), joint torque (`N·m`), and `% Break Threshold` gauges, plus default-off M24 debug overlay `ShowJointForcesAndLimits`.
- **Headless Fast-Sim Gym CLI (`KiteRuntime`):** Adds `--headless --sim-steps=<N> --sim-hz=<240..1000> --sim-trace=<path>` running unlocked faster-than-real-time simulation (`10x`–`500x` wall speed), exporting CSV/JSONL pose and joint-sensor traces, and emitting `SIM_STATE_SHA256=<hex>`.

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
