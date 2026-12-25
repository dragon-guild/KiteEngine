# Milestone 68 — Precision Multibody Physics, Industrial Joints, Simultaneous Articulations & Strict Determinism Plan

- **Status:** Planned (`0/20` checkpoints — `Phase 97.0`–`97.4`, `5` Release Waves / `10` Batches `M68-A0`..`M68-E1` / `20` Atomic Checkpoints `M68-A0.1`..`M68-E1.2`).
- **Prerequisites:** **M27 / M29D** (`Engine/Physics`, Jolt 5.2, LWC double precision), **M65** ([`Plugin Architecture 2.0`](../MILESTONE_65_PLUGIN_ARCHITECTURE_2_0/PLAN.md)), and optional showcase integration with **M66** ([`Modular Vehicles`](../MILESTONE_66_MODULAR_VEHICLE_AND_CONTRAPTION_SYSTEM/PLAN.md)) & **M67** ([`Aerodynamics & Flight`](../MILESTONE_67_AERODYNAMICS_AND_FLIGHT_SYSTEMS/PLAN.md)).
- **Scope Split:**
  - **Waves 1–4 (`M68-A0.1`..`M68-D1.2`, `16` checkpoints):** Industrial joints (`Gear`, `RackAndPinion`, `Pulley`, `Path`, `Mimic`), SI physical springs, asymmetric drives, real-time `N`/`N·m` sensors, `SimultaneousDirect` (`fp64` `Block-LDL^T`) & `FeatherstoneABA` articulation solvers, IEEE-754 strict determinism (`KiteDeterminism.cmake`, `DetMath`, `MXCSR`, `SHA-256` snapshots), `SDK::PhysicsService` v3, Editor Load Tester, `KiteRuntime --headless --sim-hz`, `AssetLinter` `J001`–`J004`, and `KiteCooker physics-verify`.
  - **Wave 5 (`M68-E0.1`..`M68-E1.2`, `4` checkpoints — `Phase 97.4`):** Dual-precision (`OFF`/`ON`) qualification, tracked hydraulic excavator + 6-DOF robot arm + gear/pulley bench + M67 helicopter `5,000:1` sling-load showcase, and closure reports.
- **Architecture Specification:** [`ARCHITECTURE.md`](ARCHITECTURE.md).
- **Watchdog Governance:** Wrap every multi-second build/test/cooker command with `python scripts/run_with_watchdog.py --inactivity-timeout 120 -- ...`; use `-j 8` for builds and pure-CPU CTest (`-L cpu -j 8`), and `-j 1` for GPU tests (`-L gpu -j 1`).

---

## Wave 1 — Header Split, Industrial Joints, SI Springs & Force/Torque Sensors (`M68-A0.1`..`M68-A1.2`, Phase `97.0`)

- [ ] **M68-A0.1 (`C68-01`)** — Split constraint and articulation declarations out of [`PhysicsScene.hpp`](../../../Engine/Physics/include/Kite/PhysicsScene.hpp) (`1,025`L -> `<= 850`L) into `Engine/Physics/include/Kite/PhysicsConstraints.hpp` and `Engine/Physics/include/Kite/PhysicsArticulation.hpp` with zero behavioral changes.
- [ ] **M68-A0.2 (`C68-02`)** — Extend `JointCommonSettings` ([`JointComponents.hpp`](../../../Engine/Scene/include/Kite/JointComponents.hpp)) with `ConstraintPriority`, `VelocityStepsOverride`, `PositionStepsOverride`, `CurrentReactionForceN`, `CurrentReactionTorqueNm`, and `CurrentMotorEffort`; add `JointSpringMode` (`FrequencyAndDamping` vs `StiffnessAndDamping` SI), asymmetric min/max motor force & torque limits, and full 6-axis `SixDOFJoint3D` servo drives (preserving M27 YAML defaults).
- [ ] **M68-A1.1 (`C68-03`)** — Implement `PhysicsIndustrialConstraints.cpp` (`<= 1,000`L) and M25-reflected ECS components for `GearJoint3D`, `RackAndPinionJoint3D`, `PulleyJoint3D`, `PathJoint3D`, and custom `JPH::TwoBodyConstraint` `KiteMimicConstraint` (`MimicJoint3D`), plus zero-alloc post-step SI reaction telemetry drain from `GetTotalLambda*`.
- [ ] **M68-A1.2 (`C68-04`)** — Add `KiteM68IndustrialJointsTests` (`-L cpu`) verifying gear velocity ratios, rack-and-pinion linear conversion, pulley mechanical advantage, Hermite path tracking, mimic gripper symmetry, SI spring calibration (`F = -kx - cv`), asymmetric hydraulic limits, and exact `N`/`N·m` static-load sensor readings.

## Wave 2 — Simultaneous `Block-LDL^T` Solver & Featherstone Articulations (`M68-B0.1`..`M68-B1.2`, Phase `97.1`)

- [ ] **M68-B0.1 (`C68-05`)** — Add M25-reflected `ArticulationGroupComponent` (`SolverMode`: `SequentialDefault`, `SimultaneousDirect`, `FeatherstoneABA`, `JointSubsteps = 1..16`, `ComplianceEps`) and `TrackedTempAllocator`-backed zero-alloc island grouping inside `ScenePhysicsBridge`.
- [ ] **M68-B0.2 (`C68-06`)** — Implement `PhysicsSimultaneousSolver.cpp` (`<= 1,000`L): substepped `fp64` Jacobian assembly and sparse **Block Cholesky $LDL^\top$** direct solver (with projected PGS inequality boundary pass) supporting closed 4-bar linkages and extreme mass ratios (`1,000:1`–`10,000:1`).
- [ ] **M68-B1.1 (`C68-07`)** — Implement `fp64` $O(N)$ **Featherstone Articulated Body Algorithm (ABA)** with implicit diagonal stiffness/damping for `1`–`32`-DOF serial robotic trees and bidirectional impulse exchange with Jolt narrowphase contact manifolds.
- [ ] **M68-B1.2 (`C68-08`)** — Add `KiteM68ArticulationSolverTests` (`-L cpu`) verifying `< 0.1 mm` stretch on a `10,000:1` multi-link suspended cable, closed 4-bar linkage stability, exact `0.0 m` joint separation on a 6-DOF robot arm, `0` steady-state heap allocations, and `<= 1.5 ms/step` Release timing.

## Wave 3 — Cross-Platform IEEE-754 Bit-Exact Determinism & `SHA-256` Snapshots (`M68-C0.1`..`M68-C1.2`, Phase `97.2`)

- [ ] **M68-C0.1 (`C68-09`)** — Add `cmake/KiteDeterminism.cmake` enforcing `/fp:precise /fp:except-` (MSVC) and `-ffp-contract=off -fno-fast-math` (Clang/GCC) across simulation modules plus `enkiTS` worker-thread `MXCSR` canonicalization (`FE_TONEAREST`, `FTZ=0`, `DAZ=0`).
- [ ] **M68-C0.2 (`C68-10`)** — Add CRT-independent minimax polynomial `Engine/Core/include/Kite/DeterministicMath.hpp` (`Sin`, `Cos`, `SinCos`, `ATan2`, `ASin`, `ACos`, `Exp`, `Pow`, `<= 1.5 ULP`) and tick-quantize async heightfield/streaming commits under `StrictDeterministicMode = true` in `PhysicsDeterminism.cpp`.
- [ ] **M68-C1.1 (`C68-11`)** — Append optional `SaveSimulationState` / `RestoreSimulationState` hooks onto `SDK::ComponentType` (`kComponentTypeV3Size`, preserving `SDK::Version == 1`), unified behind `Scene::SaveDeterministicSnapshot`, `Scene::RestoreDeterministicSnapshot`, and `Scene::ComputeSimulationStateHashSHA256()`.
- [ ] **M68-C1.2 (`C68-12`)** — Add `KiteM68DeterminismTests` (`-L cpu`) verifying bit-exact `SHA-256` digest equality over `10,000` ticks comparing `1` vs `8` worker threads, midpoint save/restore rollback parity, plugin solver state inclusion, and `DetMath` max ULP error (`<= 1.5 ULP`).

## Wave 4 — `PhysicsService` v3, Editor Load Tester, Fast-Sim Gym & Linter (`M68-D0.1`..`M68-D1.2`, Phase `97.3`)

- [ ] **M68-D0.1 (`C68-13`)** — Extend [`SDK::PhysicsService`](../../../Engine/PluginSDK/include/Kite/SDK/Physics.hpp) additively (`kPhysicsServiceV3Size`: `CreateIndustrialJoint`, `SetJointMotorTarget`, `GetJointTelemetryPOD`, `SetArticulationGroupDesc`) and add non-virtual `ABI v5` `ScriptableEntity` helpers (`GetJointReactionForce`, `GetJointReactionTorque`, `GetJointMotorEffort`, `SetHingeMotorTarget`, `SetSliderMotorTarget`, `SetSixDOFMotorTarget`, `GetSimulationStateHash`).
- [ ] **M68-D0.2 (`C68-14`)** — Build the `KiteEditor` Viewport **Interactive Physics Grabber / Load Tester** (`Shift + Right-Drag` compliance spring + live `N`/`N·m`/`% Break` readout) and default-off M24 debug overlay `ShowJointForcesAndLimits`.
- [ ] **M68-D1.1 (`C68-15`)** — Add unlocked fast-forward headless gym flags to `KiteRuntime` (`--headless --sim-steps=<N> --sim-hz=<240..1000> --sim-trace=<path>` outputting CSV/JSONL traces + `SIM_STATE_SHA256`), `AssetLinter` rules `J001`–`J004`, and `KiteCooker physics-verify <scene> --ticks 600 --threads 1,8`.
- [ ] **M68-D1.2 (`C68-16`)** — Add `KiteM68ToolingAndFastSimTests` (`-L cpu`) verifying `PhysicsService` v3 bounds/teardown, `ABI v5` sensor/motor scripting, `J001`–`J004` lint diagnostics, `physics-verify` CLI pass, and `>= 10x` real-time headless fast-sim throughput.

## Wave 5 — Dual-Precision Qualification, Robotics/Machinery Showcase & Closure (`M68-E0.1`..`M68-E1.2`, Phase `97.4`)

- [ ] **M68-E0.1 (`C68-17`)** — Author the **Tracked Hydraulic Excavator** (M66 chassis + closed-loop SI hydraulic boom/stick/bucket excavating M49 terrain) and **Clockwork Gear, Rack-and-Pinion & Pulley Test Bench** fixtures.
- [ ] **M68-E0.2 (`C68-18`)** — Author the **6-DOF Industrial Robot Arm** (`FeatherstoneABA` + `MimicJoint3D` gripper, `1,000 kg` payload, `< 0.05 mm` repeatability) and **M67 Helicopter `5,000 kg` Multi-Link Sling-Load** (`SimultaneousDirect`, `5,000:1` mass ratio) showcase fixtures.
- [ ] **M68-E1.1 (`C68-19`)** — Qualify all `KiteM68*` suites under **both** `KITE_PHYSICS_DOUBLE_PRECISION=OFF` and `KITE_PHYSICS_DOUBLE_PRECISION=ON` (Debug & Release builds `-j 8`, `-L cpu -j 8`), verify `verify_runtime_export.py` Shipping exports, and run `KiteCooker physics-verify` (`0` hash mismatches).
- [ ] **M68-E1.2 (`C68-20`)** — Verify `python scripts/check_architecture.py` (`0` violations), `audit_editor_ui_colors.py` (`0` violations), TU line-count audit (`<= 1,000`L across `Engine/Physics` & new files), update [`docs/guides/PHYSICS_GUIDE.md`](../../guides/PHYSICS_GUIDE.md), and publish `docs/reviews/M68_PHYSICS_SIM_SCORECARD.md` and `docs/reviews/M68_CLOSURE_REPORT.md`.

---

## Verification Matrix

| Gate | Target / Command | Status |
| :--- | :--- | :---: |
| Industrial Joints, SI Springs & `N`/`N·m` Sensors | `KiteM68IndustrialJointsTests` (Debug & Release, `-L cpu`) | `Planned` |
| `Block-LDL^T` `10,000:1` Chain & `FeatherstoneABA` | `KiteM68ArticulationSolverTests` (`< 0.1 mm` stretch, `0.0 m` ABA error, `0` allocs) | `Planned` |
| Bit-Exact IEEE-754 Determinism & `SHA-256` Rollback | `KiteM68DeterminismTests` (`1` vs `8` threads over `10,000` ticks, `<= 1.5 ULP`) | `Planned` |
| `PhysicsService` v3, `J001`–`J004` Lint & Fast-Sim Gym | `KiteM68ToolingAndFastSimTests`, `KiteCooker physics-verify`, `--sim-hz=240..1000` | `Planned` |
| Dual Precision (`DOUBLE_PRECISION=OFF` & `ON`) | Full `KiteM68*` CPU matrix on both precision builds | `Planned` |
| Architecture & TU Hygiene Audit | `python scripts/check_architecture.py` (`0` violations), `Engine/Physics` all files `<= 1,000`L | `Planned` |
| Interactive Load Tester & Showcase Walkthrough | Manual `Shift+Right-Drag` grabber, `ShowJointForcesAndLimits`, Excavator/Robot/Sling-Load in `KiteEditor` | `Planned` |
